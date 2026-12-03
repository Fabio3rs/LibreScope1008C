# Revisão semântica de constantes numéricas

## Inventário inicial

A primeira rodada e a coleta direcionada com LLVM 23.1.3 registraram
5.794 diagnósticos únicos de literais numéricos. A coleta direcionada
cobriu 135 unidades de tradução Windows e registrou 27.945 avisos,
dos quais 22.151 eram repetições em headers. Os aliases contam uma vez
por ocorrência. Os arquivos `before.log` e `before-unique.tsv` ficam em
`.work/tidy/numeric/`, gerados com o runner e o sumarizador da
[infraestrutura validada](clang-tidy-windows.md).

| Local da ocorrência | Diagnósticos únicos iniciais |
| --- | ---: |
| `include/` | 470 |
| `src/` | 628 |
| `qml/` | 87 |
| `ui/` | 85 |
| `tools/` | 115 |
| `benchmarks/` | 310 |
| `tests/` | 4.099 |
| Total | 5.794 |

## Balanço após as alterações

| Métrica | Inicial | Medição atual |
| --- | ---: | ---: |
| Unidades de tradução Windows | 135 | 135 |
| Erros de análise | 0 | 0 |
| Emissões | 27.945 | 9.670 |
| Emissões repetidas em headers | 22.151 | 6.893 |
| Diagnósticos únicos | 5.794 | 2.777 |

O balanço usa as mesmas 135 unidades e o mesmo filtro de diagnósticos,
com aliases e avisos repetidos deduplicados. Os dois checks apontaram
as mesmas 2.777 ocorrências únicas na coleta final. O log
`after-final-semantic-review.log`, a lista `after-final-semantic-review-unique.tsv`,
a comparação `by-file.tsv` e o inventário por linha
`after-final-semantic-review-context.tsv` estão em `.work/tidy/numeric/`.
O checkpoint anterior tinha 2.789 ocorrências, 12 a mais nos testes
de escrita, histórico local e locale. A unidade
nova `src/service/usb_calibration.cpp`
está fora das 135 unidades do inventário original.

| Componente responsável | Inicial | Medição atual |
| --- | ---: | ---: |
| USB, calibração e gerador | 359 | 73 |
| LSREC e gravação | 135 | 30 |
| RPC e serialização | 24 | 2 |
| Aquisição e temporização | 94 | 17 |
| Filas e memória | 5 | 0 |
| Compressão e recuperação | 315 | 84 |
| DSP e análise automotiva | 171 | 21 |
| Renderização e interface | 329 | 44 |
| Benchmarks fora da compressão | 206 | 9 |
| Testes e fixtures | 3.937 | 2.472 |
| Outros formatos e utilitários | 219 | 25 |
| Total | 5.794 | 2.777 |

## Protocolo USB

| Contrato | Constantes e evidência |
| --- | --- |
| Pacote bulk | `USB_BULK_PACKET_BYTES` representa os 64 bytes dos endpoints do instrumento. O backend usa o mesmo tamanho de buffer para receber pacotes de aquisição, respostas curtas e blocos do gerador. [Descritor e captura física](../reverse-engineering/usb-physical-capture-analysis.md) |
| Gerador B8 e BA | `DigitalPatternPackets::CHUNK_HEADER_BYTES` conta opcode e índice de B8. A constante existente `positions_per_chunk` continua a representar os 62 estados do payload. `GENERATOR_READBACK_COUNT_BYTES` conta os dois bytes de comprimento em BA. `GENERATOR_FIRST_REPLY_POSITIONS` representa os 62 estados da primeira resposta. A igualdade das duas capacidades resulta de campos com funções independentes. [Formato do gerador](../reverse-engineering/generator.md) |
| Poll A5 | `CAPTURE_POLL_REPLY_BYTES` representa o comprimento da resposta. `CAPTURE_READY_STATE` dá nome ao estado que libera a leitura dos bancos. As verificações de eco reutilizam `CommandOpcode::PollCapture`. [Sequência Triggered](../reverse-engineering/usb-protocol.md) |
| Temperatura E6 | `TEMPERATURE_ADC_READINGS` conta as cinco palavras de 16 bits e `TEMPERATURE_REPLY_BYTES` representa o comprimento de 10 bytes. A conversão mantém a divisão inteira da soma e os coeficientes da fórmula. |
| Calibração de fábrica | `ZERO_CALIBRATION_BYTES` cobre B5/B6. `AMPLITUDE_CALIBRATION_BYTES` cobre F7/F8 e os `AMPLITUDE_TAIL_READ_BYTES` de FA. Os decodificadores avançam por `CALIBRATION_WORD_BYTES` em little-endian. A escrita distingue `ZERO_WRITE_PAYLOAD_BYTES`, `AMPLITUDE_FULL_WRITE_PAYLOAD_BYTES` e `AMPLITUDE_TAIL_WRITE_PAYLOAD_BYTES`. A sequência reaproveita os cinco valores existentes de `CommandOpcode`. [Captura e rotinas da EEPROM](../reverse-engineering/evidence-log.md) |
| Aquisição | `KEEPALIVE_INTERVAL` representa o intervalo nominal de 30 ms de F3. A espera de 30 ms do poll Roll tem uma finalidade independente. `MAX_SCAN_WINDOW_BYTES` representa o limite de 8.000 bytes anunciado por C9, documentado na rotina da DLL. [Keepalive, Roll e Scan](../reverse-engineering/usb-protocol.md) |

O valor `0x0BB0` permanece literal para facilitar a comparação com a
captura de partida. Uma consulta C9 anunciou 2.992 bytes, um CA entregou
64 bytes e a consulta seguinte devolveu zero. O significado do payload
inicial continua pendente, assim como o prazo de expiração do watchdog
no firmware. Os bytes das fixtures de replay e os índices de campos
curtos foram preservados. [Protocolo USB](../reverse-engineering/usb-protocol.md)

A coleta após o grupo USB registrou 5.772 diagnósticos únicos e 27.656
avisos nas mesmas 135 unidades, com zero erros. O build Qt concluiu.
No CTest, 86 de 87 casos passaram. `UsbReplayTest.RangeTiming` verificou
807.000 ns contra o mínimo esperado de 3.000.000 ns. Em execução
isolada, passou uma vez e falhou na tentativa seguinte. A mesma
asserção já falhava no log da rodada anterior
`.work/tidy/round-2/ctest-qt-final-isolated.log`.

## Formato LSREC

- Os quatro códigos `BLOCK_TIME_*` nomeiam os bits de qualidade temporal
  que entram no CRC do cabeçalho de bloco. O código zero continua
  representando arquivos legados.
- `CAPTURE_SESSION_UUID_BYTES` e `CAPTURE_SESSION_UUID_TEXT_LENGTH`
  ligam o tamanho binário e o tamanho textual aos respectivos
  consumidores. Os tamanhos e offsets `SEGMENT_*` descrevem a extensão
  v5, com 16 bytes de UUID, quatro de índice e quatro de CRC. O CRC
  continua cobrindo os primeiros 20 bytes. [Formato da extensão](capture-rotation-and-manifest.md)
- `CRC32_TABLE_ENTRIES`, `CRC32_SLICE_BYTES`, `BITS_PER_BYTE`,
  `REFLECTED_IEEE_POLYNOMIAL` e `Crc32::INITIAL_REMAINDER` descrevem
  a tabela IEEE e sua implementação. A ordem dos termos no cálculo
  slicing-by-8, os índices de cada fatia e as máscaras hexadecimais
  ficam explícitos. [Cobertura do CRC de bloco](recording-format.md)
- Permanecem literais os tamanhos das asserções de layout, os pontos de
  hífen no UUID e os bytes esperados nos testes de formato. Essa
  duplicação mantém as verificações independentes do código que
  serializa os dados.

Nas mesmas 16 unidades de gravação, os diagnósticos únicos passaram de
966 para 937 e as emissões de 2.886 para 2.476. O build Qt concluiu.
Passaram todos os 47 casos da seleção de gravação, recuperação e
rotação. A seleção complementar de integridade LSREC, gravação e
compressão passou em 61 casos, incluindo o vetor independente do CRC,
a codificação da identidade e as fronteiras de bytes de v3 a v5.
As duas seleções têm testes em comum.

## RPC e transporte local

- `FRAME_PAYLOAD_SIZE_OFFSET_BYTES` identifica o campo u32 no offset 16.
  O decodificador usa o tamanho de `frame_magic` para avançar após a
  assinatura. `WIRE_BITS_PER_BYTE` preserva os deslocamentos da
  serialização little-endian. Os tamanhos em `WireArithmetic` continuam
  expressando diretamente as quatro larguras aceitas.
- `FNV1A_OFFSET_BASIS` e `FNV1A_PRIME` nomeiam os parâmetros de 32 bits
  usados para calcular os IDs de métodos e eventos. Os resultados
  esperados em `StableIdentifiers` e os bytes de `GoldenVector`
  permanecem independentes. [Arquitetura RPC](rpc-refactoring.md)
- `DEFAULT_PREVIEW_RATE_HZ` e `MAX_PREVIEW_RATE_HZ` distinguem o valor
  inicial de 20 Hz do máximo aceito de 1.000 Hz. `MAX_SERVICE_NAME_BYTES`
  limita o nome a 64 bytes. `STATUS_RECHECK_INTERVAL` define a espera
  máxima de 100 ms do publicador e `PEER_READ_BUFFER_BYTES` define o buffer
  de leitura de 64 KiB. O buffer de leitura é independente do limite de
  payload RPC. [Serviço local](local-service.md)

Nos arquivos alterados, a seleção de cinco unidades registrou 17
diagnósticos únicos antes e 5 depois. O build Qt e os 16 testes de
contratos, serialização e serviço passaram.

## Aquisição, temporização e filas

- `AcquisitionOptions::MAX_RECORDING_FLUSH_MS` unifica a validação de
  60.000 ms na CLI e no RPC. O valor padrão continua vindo de
  `RecordingQueue::default_flush_interval`. `DEFAULT_DURATION_S` é o
  valor inicial da CLI e `MAX_STATUS_INTERVAL_S` limita as linhas
  periódicas a um intervalo de até 86.400 s.
- `ACQUISITION_MONITOR_INTERVAL` é a espera de 500 ms da monitoração
  de sessão. `PREVIEW_PUBLISH_INTERVAL` é a janela de 100 ms que
  limita a produção da prévia e tem função independente de
  `STATUS_RECHECK_INTERVAL` no publicador RPC.
- `MAX_HISTORY_BYTES` é o teto de 512 MiB para histórico, compartilhado
  pelas duas rotas de configuração. `AUTO_QUEUE_MEMORY_DIVISOR`,
  `AUTO_QUEUE_MIN_BYTES` e `AUTO_QUEUE_MAX_BYTES` formam a regra de
  5% da memória disponível entre 16 e 512 MiB para a fila da CLI.
  `AVAILABLE_MEMORY_FIELD` e `BYTES_PER_KIB` descrevem o campo e a
  conversão nas plataformas que fornecem `/proc/meminfo`.
- `RETAINED_SLOTS_AFTER_BACKLOG`, `TRIM_BUDGET_DIVISOR` e
  `UNBUDGETED_TRIM_THRESHOLD_BYTES` descrevem a devolução de memória.
  `DEFAULT_BLOCK_TIMEOUT` é a espera de um segundo no modo de
  contrapressão. [Política de filas](queue-and-memory-budget.md)
- `SampleBatchPool` compartilha `DEFAULT_SPARE_BATCHES` e
  `DEFAULT_CHANNEL_CAPACITY_SAMPLES` entre os dois locais de
  inicialização. A capacidade de 4.000 é o padrão do parâmetro
  existente. O membro que o armazena ainda não é consultado para
  reservar memória.

Nas oito unidades selecionadas, os arquivos alterados passaram de 44
para 20 diagnósticos únicos. O build Qt e os 51 testes de aquisição,
histórico, pool, fila e serviço passaram.

## Compressão e recuperação

- `ZSTD_FRAME_MAGIC`, `ZSTD_SKIPPABLE_FIRST_MAGIC` e
  `ZSTD_SKIPPABLE_LAST_MAGIC` unificam a identificação de frames
  Zstd no inspetor e nos leitores. Os valores de metadados próprios
  do contêiner continuam definidos separadamente.
  `SKIPPABLE_FRAME_HEADER_BYTES` nomeia o prefixo de oito bytes.
- `MAX_EMBEDDED_LSREC_HEADER_BYTES` identifica o limite de leitura
  de 4.096 bytes dos leitores experimentais. `INITIAL_FRAME_PROBE_BYTES`
  e `DECODE_PROBE_BUFFER_BYTES` descrevem as alocações de 256 KiB e
  64 KiB na busca de frames sem tabela.
- O CRC da tabela de grupos reutiliza `Crc32::INITIAL_REMAINDER`.
  `CHECKSUM_READ_BUFFER_BYTES` identifica o lote de 64 KiB usado na
  leitura para checksum de segmentos. As máscaras dos filtros
  reversíveis permanecem literais para mostrar a divisão de bits.
  [Varredura e recuperação de frames](../benchmarks/lsrec-compression.md)

Nas nove unidades selecionadas, os arquivos alterados passaram de
197 para 182 diagnósticos únicos. O build Qt e os 79 testes de
compressão, integridade, replay indexado e rotação passaram.

## DSP e análise automotiva

- A FFT distingue `MIN_INPUT_SAMPLES` de
  `MIN_REQUESTED_FFT_SAMPLES`, ambos com 16 amostras.
  `MIN_AUTO_FFT_SAMPLES` e `MIN_CONFIGURED_FFT_SAMPLES` são
  pisos de 256 em dois caminhos distintos. `MAX_FFT_SAMPLES`
  preserva o teto de 65.536. O tamanho padrão
  `DEFAULT_FFT_SAMPLES` de 1.024 é compartilhado com a apresentação.
- `NEAR_ZERO_MAGNITUDE_V` e `NEAR_ZERO_DISPLAY_DB` nomeiam o ramo
  de exibição para bins quase nulos. Os coeficientes Hann, Hamming,
  Blackman, Bartlett e flat-top permanecem junto das fórmulas.
  [FFT](fft-integration.md)
- A análise CKP nomeia `MISSING_TOOTH_MIN_PERIOD_RATIO`,
  `TWO_MISSING_TEETH_MIN_PERIOD_RATIO`, `MIN_VALID_CKP_RPM` e
  `MAX_VALID_CKP_RPM`. A análise do injetor nomeia
  `MIN_INJECTOR_SAMPLES`, `BASELINE_WINDOW_SAMPLES`,
  `SWITCH_ON_THRESHOLD_V`, `POST_FLYBACK_SKIP_SAMPLES`,
  `MIN_INJECTION_TIME_MS`, `MAX_INJECTION_TIME_MS`,
  `MIN_FLYBACK_V` e `LOW_FLYBACK_THRESHOLD_V`. São decisões do
  algoritmo, com os mesmos tipos `float` e `double` e as mesmas
  comparações estritas.
  [Análise automotiva](automotive-analysis-pipeline.md)

Os arquivos alterados passaram de 104 para 73 diagnósticos únicos
na seleção DSP. O build Qt passou. O CTest aprovou 46 casos e pulou
os dois casos opcionais que requerem `LIBRESCOPE_VENDOR_WFM_DIR`.

## Renderização, benchmarks e testes

- Qt Quick e Widgets compartilham as dez divisões horizontais e oito
  verticais do osciloscópio. A grade gera linhas nas duas bordas.
  `DASHES_PER_GRID_LINE` e `TICK_INTERVALS_PER_DIVISION` são decisões
  de desenho dos respectivos renderizadores. A grade angular e o
  espaçamento em pixels das pistas do gerador têm constantes próprias.
  A paleta continua em RGB hexadecimal. [Scene Graph](scene-graph-renderer.md)
- O benchmark de renderização usa `FRAMES_PER_RENDERER` para comparar
  40 frames em cada caminho. A taxa amostral e período, largura e
  altura do pulso nomeiam apenas a carga sintética. No pipeline, as
  constantes de tamanho e contagem descrevem as repetições de FFT e
  das medições físicas. Matrizes de tamanhos, modelos sintéticos e
  percentis permanecem explícitos.
  [Benchmark do pipeline](performance-baseline-and-profiling.md)
- `SampleBatchPoolBasic` distingue a capacidade reservada do número
  de amostras preenchidas. A expectativa usa o valor da própria
  fixture. Bytes de replay e vetores de bytes esperados para RPC e
  LSREC continuam independentes das constantes de produção.

Os arquivos de renderização alterados passaram de 144 para 129
diagnósticos únicos. Passaram 35 testes, incluindo os casos de
interface Qt Quick e Widgets. Os dois arquivos de benchmark passaram
de 162 para 156 diagnósticos únicos. Passaram os três benchmarks do
CTest.

## Validação após calibração

| Build Windows | Primeira execução após calibração | Reexecução isolada |
| --- | --- | --- |
| Qt Quick e Widgets, GCC 13.1 | 485 aprovados, dois AMR opcionais pulados e uma falha em `RangeTiming` | `RangeTiming` passou na segunda tentativa |
| Headless, GCC 16.2 | 343 aprovados, uma falha em `GracefulShutdownSavesVerifiedRecording` e um timeout em `V5IntegrityAcrossByteBoundaries` | Ambos passaram na primeira tentativa |

Os dois builds concluíram. Passaram os testes de conversão e comandos
de calibração, incluindo `WriteCalibrationEncoders` e
`ShortFactoryCalibrationReply`. Com os AMR de fornecedor habilitados
em execução separada, `IgnitionSecondaryRealAmr` passou e
`InjectorRealAmr` voltou a falhar na asserção `diag_real.valid`.
A primeira rodada reproduziu essa falha antes das alterações.
A validação de USB usou replay e fixtures. [Primeira rodada](clang-tidy-windows.md)

Os logs correspondentes são `build-verified-*.log`,
`ctest-verified-*.log`, `ctest-verified-*-retry.log` e
`ctest-vendor-amr.log`.

## Literais mantidos e pendências

| Família | Decisão |
| --- | --- |
| Códigos USB e capturas | As sequências reproduzidas em testes, como `A5 5A → A5 02` e as respostas da EEPROM, continuam em hexadecimal. O corpo do primeiro pacote que segue `C9 = 0x0BB0` e o prazo de expiração do firmware permanecem sem interpretação conclusiva. |
| Poll e janela Triggered | As capturas confirmam o segundo byte `0x5A` da consulta A5. Sua função no firmware e o significado físico do estado 3 continuam desconhecidos. As profundidades de AC e os divisores de clock de amostras pertencem a contratos distintos. O divisor literal `17875` do cálculo AC foi preservado mesmo com a proximidade de `1e6 / 56` na taxa medida. [Disparo e temporização](../reverse-engineering/usb-protocol.md) |
| Taxas e correções de engenharia reversa | As tabelas de taxas por modo e de faixas estão próximas dos seletores que lhes dão unidade e significado. Os coeficientes de B9 continuam na expressão que reproduz a DLL. O efeito elétrico do argumento B9 continua pendente de medição. [Gerador](../reverse-engineering/generator.md) |
| Calibração | Os valores nominais em `ZeroCalibrationTable::words` representam dados por faixa e canal. Comentários já identificam os grupos. A justificativa experimental dos limites de aceitação e de fallback de zero e ganho permanece pendente. |
| Layout e bits | Asserções com tamanhos de LSREC e contêineres experimentais preservam a checagem contra números independentes do tipo compilado. Máscaras de ADC e dos filtros reversíveis representam diretamente os bits que são mantidos. |
| Fórmulas e dados | Os coeficientes de janela e fórmulas de escala mantêm a correspondência direta com as expressões originais. Índices de elementos óbvios, cores RGB, matrizes de cargas e valores esperados de fixtures permanecem junto ao uso. |

Nenhuma supressão foi introduzida. O inventário mantém visíveis os
literais preservados e os candidatos ainda sem decisão específica.

## Formatos legados

- SQU compartilha `MAGIC_BYTES` e os offsets de microssegundos por
  posição, contagem de trilhas, contagem de posições e níveis iniciais
  entre leitura e escrita. `POSITION_OUTPUT_BITS`,
  `INITIAL_LEVEL_WORDS` e `MAX_FILE_TRACK_COUNT` identificam,
  respectivamente, os oito bits utilizáveis por posição, as oito
  palavras de metadados e o limite de 16 aceito no campo de trilhas.
  O efeito elétrico dos níveis iniciais permanece pendente.
  [Evidência SQU](../reverse-engineering/generator.md)
- RFC nomeia os offsets da palavra alta da contagem, do código V/div
  e do zero ADC. Os bytes de referência usados em testes permanecem
  independentes. [Layout RFC](reference-trace-rfc.md)
- DRC nomeia o modo de trigger por canal, os comprimentos de seus
  campos comuns, os comprimentos em torno da seção FFT, os offsets e
  limites de escala e base de tempo e o lote de 8.192 amostras.
  Os 2.934 bytes finais continuam tratados em conjunto. O modo 3 e
  a seção FFT têm evidência do leitor original e fixtures sintéticas.
  [Metadados Scope](../reverse-engineering/legacy-formats.md)

Os builds Qt e headless passaram. Os recortes do CTest passaram em
47 e 14 casos, respectivamente. A regravação de cinco fixtures SQU
produziu o mesmo SHA-256 para cada arquivo original.

Após esses ajustes, o CTest completo aprovou 486 casos no build Qt
e 345 no headless. O Qt pulou os dois AMR opcionais. As suítes foram
executadas separadamente com `--repeat until-pass:3 --parallel 4`.
Os resultados estão em `ctest-complete-qt.log` e
`ctest-complete-headless.log`.

## Segunda passagem pelos contratos

| Recorte | Unidades | Diagnósticos nos arquivos do grupo | CTest Qt |
| --- | ---: | ---: | ---: |
| USB e geometria de aquisição | 7 | 117 → 79 | 63 aprovados |
| LSREC, manifesto e índice | 16 | 102 → 83 | 120 aprovados |
| Aquisição, histórico e pipe Windows | 11 | 15 → 8 | 46 aprovados |
| Ignição e smoke Qt Quick | 3 | 476 → 437 | 8 aprovados e 2 AMR opcionais pulados |

- USB compartilha `ANALOG_INPUT_CHANNELS` entre A2, AA, o backend e o
  desentrelaçamento. `CHANNEL_SETTINGS_COMMAND_BYTES` contabiliza o
  opcode seguido de um byte por entrada. O comprimento de AC foi nomeado
  separadamente em `HORIZONTAL_TRIGGER_COMMAND_BYTES`, incluindo o tipo
  do último pacote confirmado. `PEAK_RATE_PRE_TRIGGER_PERCENT` fixa os
  50% de AC em 2,4 MSa/s e serve à validação do backend, CLI e RPC.
- `TRIGGERED_WINDOW_BYTES` é o comprimento total observado de 8.000 bytes
  para o tratamento das últimas linhas. `DEFAULT_TRIGGER_POSITION_REFERENCE_WORDS`
  é a profundidade de referência de AC em palavras e tem exceções por
  base de tempo. `PRE_TRIGGER_BACKOFF_BYTES` preserva a correção de
  quatro bytes comprovada para o caso de banco inicial cheio.
  [Janela e posição de disparo](../reverse-engineering/usb-protocol.md)
- `AUTO_TRIGGER_DELAY`, `TRIGGER_POLL_INTERVAL` e
  `TRIGGER_POLL_TIMEOUT_MS` nomeiam a espera para forçar disparo, a
  cadência de consulta e o timeout de transferência. O timer Win32
  mantém `RELATIVE_FIRST_POLL_DUE_100NS`. `ROLL_STARTUP_SETTLE`,
  `SCAN_FORCE_TRIGGER_DELAY` e `SCAN_STARTUP_POLL_INTERVAL` são
  esperas de partida. `CONTINUOUS_TRANSFER_TIMEOUT_MS`,
  `SCAN_OR_EMPTY_STREAM_POLL_INTERVAL` e
  `ROLL_LOW_BACKLOG_POLL_INTERVAL` são parâmetros de sessão ativa.
  Os 30 ms de Roll e de keepalive são políticas independentes.
- LSREC usa `CAPTURE_SIGNATURE_BYTES` para os oito bytes das assinaturas
  e `CAPTURE_CHANNEL_SLOTS` para os oito slots representáveis. As
  asserções independentes de layout e os índices da tabela CRC
  permanecem literais. O manifesto compartilha `MANIFEST_CRC32_PREFIX`,
  `MANIFEST_CRC32_HEX_DIGITS` e `MANIFEST_CRC32_BASE` entre escrita e
  leitura e preserva a sintaxe com oito dígitos. A estimativa do
  timestamp mantém `NANOSECONDS_PER_SECOND` e o limite exclusivo
  `UINT64_UPPER_BOUND_EXCLUSIVE` em `long double`.
- `DEFAULT_DISK_RESERVE_BYTES` explicita a reserva de 100 MiB.
  `DENSE_ATTRIBUTES_MIN_BLOCKS` identifica o mínimo de 4.096 blocos
  antes de considerar o índice denso. `MARKER_SEARCH_BUFFER_BYTES` é
  o lote de 64 KiB da busca de marcador na recuperação.
  [LSREC](recording-format.md) [Manifesto](capture-rotation-and-manifest.md)
- `CONTINUITY_TOLERANCE_SAMPLES` nomeia o limite estrito de um quarto
  de amostra ao juntar blocos, independente da margem de alocação.
  `CAPACITY_SLACK_DIVISOR` e `CAPACITY_SLACK_ELEMENTS` preservam a
  margem do histórico reciclado. A segunda se aplica em elementos do
  contêiner, incluindo caracteres de `session_id`. No Windows,
  `PIPE_OUTBOUND_BUFFER_BYTES` e `PIPE_INBOUND_BUFFER_BYTES` são os
  tamanhos em bytes fornecidos ao sistema na criação do pipe.
  `CONNECT_POLL_INTERVAL_MS` só se aplica à espera de conexão.
- Na ignição, `MIN_IGNITION_SAMPLES`, `CLIP_SAMPLE_DISTANCE`,
  `CLIP_COUNT_THRESHOLD`, `CLIP_PEAK_THRESHOLD` e
  `NEGATIVE_PEAK_DOMINANCE_RATIO` descrevem as verificações de entrada,
  saturação e polaridade. `FIRING_BASE_PEAK_FRACTION`,
  `DWELL_MIN_PEAK_INDEX`, `DWELL_SEARCH_FLOOR_INDEX` e
  `DWELL_MAX_STEP` descrevem a busca antes do pico.
  `POST_PEAK_SKIP_SAMPLES`, `BURN_PLATEAU_PEAK_FRACTION`,
  `BURN_SEARCH_TAIL_SAMPLES`, `BURN_BREAK_RATIO` e
  `BURN_BREAK_MARGIN` delimitam o patamar seguinte.
- `MIN_OSCILLATION_TAIL_SAMPLES`, `OSCILLATION_SEARCH_SAMPLES` e
  `OSCILLATION_MIN_STEP` descrevem as oscilações após a queima.
  `SECOND_SPARK_MIN_PEAK_FRACTION`, `SECOND_SPARK_SKIP_SAMPLES` e
  `MIN_SPARK_PERIOD_S` delimitam o segundo disparo para estimar RPM.
  `MIN_FIRE_PEAK_KV` e `MIN_FIRE_PEAK_V` seguem os ramos da unidade
  de entrada. `SHORT_BURN_THRESHOLD_MS` e `LONG_BURN_THRESHOLD_MS`
  nomeiam a avaliação qualitativa. As margens de amplitude sem sufixo
  estão na unidade das amostras recebidas. Esses nomes descrevem
  heurísticas locais. A origem experimental dos limiares permanece
  pendente. [Análise automotiva](automotive-analysis-pipeline.md)
- `EVENT_PUMP_INTERVAL` é a cadência de 25 ms das esperas do smoke test
  Qt Quick que cedem ao loop de eventos. As contagens de iterações e
  os valores de entrada e saída continuam específicos de cada cenário.
  Em `UsbReplayTest`, bytes de transações, números de frames e
  comprimentos truncados continuam explícitos para conferir a captura.
  Em `LsrecCompressionTest`, os cortes, índices e vetores de bytes
  exercitam a recuperação e a compatibilidade independentemente dos
  limites da implementação. Em `TwentyMeasurementsTest`, amplitudes,
  frequência, tolerâncias e resultados esperados descrevem a forma
  de onda sintética e sua resposta esperada.

Os builds Windows de Qt e headless concluíram após essa passagem.
O CTest completo aprovou **486 no Qt** e **345 no headless**.
O Qt pulou os dois AMR opcionais e `UsbReplayTest.RangeTiming`
passou na segunda tentativa. Com as fixtures AMR habilitadas em
execução separada, ignição passou e o injetor repetiu a falha já
registrada em `diag_real.valid`. Os logs são `ctest-semantic-qt.log`,
`ctest-semantic-headless.log` e `ctest-semantic-vendor-amr.log`.

## Bits de diretório, exportação e cenários de teste

| Recorte | Unidades | Diagnósticos nos arquivos do grupo | CTest Qt |
| --- | ---: | ---: | ---: |
| Diretório colunar experimental | 2 | 40 → 19 | 22 aprovados |
| Exportação em fluxo e relatórios | 4 | 90 → 52 | 41 aprovados |
| Temporização do gerador | 5 | 57 → 53 | 66 aprovados |
| Fixtures de medidas e compressão | 2 | 384 → 367 | 35 aprovados |
| Planos de bits e reconstrução do manifesto | 2 | 45 → 29 | 24 aprovados |

- AoS e SoA compartilham `HEADER_KEEP_BLOCK_CRC` e
  `HEADER_SPLIT_STATES`. Só AoS aceita `AOS_SEPARATE_CRC_COLUMN`.
  Os layouts filtrados usam os bits `FILTERED_*` para sequência
  consecutiva, colunas constantes, palavras ADC finais, CRCs e estados
  de fragmentação. As máscaras de validação são a união dos bits
  aceitos em cada layout. Os tipos dos bits continuam `unsigned`.
  [Layouts e estratégias de CRC](../benchmarks/lsrec-compression-advanced.md)
- `VARINT_PAYLOAD_BITS`, `VARINT_CONTINUATION_BIT` e
  `VARINT_PAYLOAD_MASK` são compartilhados entre escrita e leitura.
  `MAX_U64_VARINT_BYTES` e `LAST_U64_VARINT_SHIFT` delimitam a leitura
  em dez bytes. A máscara `0x7EU` continua explícita para mostrar
  quais bits do último byte causam overflow. Os deslocamentos dos
  inteiros little-endian e as máscaras de bytes permanecem literais.
  `MAX_DIRECTORY_BLOCKS` é o limite de alocação do decodificador do
  diretório. O limite de entradas do índice do contêiner é independente.
  Um comparador compilou o codificador de `HEAD` e o atual e obteve
  bytes idênticos em 24 combinações de layout, estratégia de CRC e
  conjunto de entradas. Os conjuntos cobrem colunas constantes,
  fragmentos, palavras ADC finais e regressão temporal.
- A exportação usa `DEFAULT_CHUNK_SAMPLES`,
  `MIN_EXPORT_CHUNK_SAMPLES`, `DEFAULT_VOLTAGE_DECIMALS`,
  `FIXED_DECIMAL_BUFFER_BYTES` e `CSV_OUTPUT_BUFFER_BYTES`. Reutiliza
  `CAPTURE_CHANNEL_SLOTS` para os slots do LSREC. As nove casas
  de taxa por span, tempo relativo, carimbo absoluto e relógio
  legado têm nomes próprios. O carimbo absoluto conserva a divisão
  e o resto inteiros por `NANOSECONDS_PER_SECOND`. O AMR escreve a
  assinatura existente pelo tamanho do seu array.
  [Exportação em fluxo](streaming-export.md)
- Relatórios reutilizam `WAVEFORM_HORIZONTAL_DIVISIONS` e
  `WAVEFORM_VERTICAL_DIVISIONS`. `MIN_CHART_WIDTH_PX` e
  `MIN_CHART_HEIGHT_PX` são os limites da imagem. As constantes
  `BADGE_*` identificam a altura, o preenchimento horizontal e a
  reserva no fim da linha das etiquetas.
  `PDF_PAGE_MARGIN_MM` e `PDF_RESOLUTION_DPI` nomeiam a paginação.
  `TABLE_VOLTAGE_DECIMALS` e `TABLE_TIME_DECIMALS` são a precisão
  própria da tabela de relatório. Paletas em RGB e medidas pontuais
  de estilo permanecem visíveis no código de desenho.
  [Relatórios e exportação](reporting-and-export.md)
- `B9_LONG_INTERVAL_MIN_US` liga o ramo de 20 µs do codificador à
  atualização exclusiva de B9. O limite de 30.000.000 µs por posição
  é compartilhado com `kMaxSpeedUs` e o editor reaproveita os limites
  do modelo antes da conversão para USB. `STREAMED_READBACK_TIMEOUT_MS`
  vale para a espera de continuação sem requisição adicional.
  Os coeficientes da DLL permanecem junto da fórmula e a duração
  elétrica ainda requer medição. [Gerador](../reverse-engineering/generator.md)
- Nas fixtures, `HIGH_PHASE_SAMPLES`, `OVERSHOOT_SAMPLES` e
  `PRESHOOT_SAMPLES` identificam trechos distintos da onda quadrada.
  Os valores esperados da medição permanecem literais. Nas esperas de
  compressão, o período da fixture em nanossegundos, a taxa amostral
  e o intervalo de fsync continuam independentes dos defaults de
  produção. `FSYNC_TEST_WAIT` é a espera do teste entre verificações.
- O índice `after-export-recovery-merged-assertions.tsv` registra 70 operandos
  numéricos e 160 tolerâncias independentes em seis arquivos de testes
  de medidas, matemática, cursores, FFT, XY e correções. Cada argumento
  consiste em um literal numérico reconhecido pela posição do
  diagnóstico no argumento. As expressões compostas e as comparações
  fora dos macros reconhecidos continuam no inventário geral.
- `RAW16_BIT_PLANES` e `FLOAT32_BIT_PLANES` ligam o tamanho filtrado
  aos laços de escrita e leitura. `SAMPLES_PER_PLANE_BYTE` e
  `PLANE_BYTE_ROUNDING_SAMPLES` preservam o arredondamento para bytes
  inteiros com a mesma ordem aritmética. As máscaras e os deslocamentos
  que mostram a posição física do bit foram preservados. A reconstrução
  de manifesto reaproveita `CAPTURE_SESSION_UUID_BYTES`,
  `MANIFEST_CRC32_PREFIX` e `MANIFEST_CRC32_HEX_DIGITS` do formato.

A suíte completa aprovou 486 casos no Qt e 345 no headless, com dois
AMR opcionais pulados no Qt. Depois do ajuste dos planos de bits e do
manifesto, os alvos afetados recompilaram e os 24 casos de compressão e
recuperação passaram em cada build. Os logs estão em
`ctest-export-columnar-*.log` e `ctest-inverse-recovery-*.log`.

## Layout dos contêineres experimentais, replay e fixtures USB

| Recorte | Diagnósticos nos arquivos do grupo | Validação |
| --- | ---: | --- |
| `experimental_containers.cpp` e `arch_e_v2.cpp/.hpp` | 121 → 51 | 22 testes de compressão em cada build e 16 comparações binárias |
| Orçamentos no replay de DRC e LSREC | 5 → 1 | Suíte Qt |
| Temporização em `usb_replay_test.cpp` | 672 → 671 | Suítes Qt e headless |

- `SKIPPABLE_HEADER_BYTES` e `SKIPPABLE_PAYLOAD_SIZE_OFFSET_BYTES`
  ligam a escrita de metadados ao avanço dos leitores. A tabela Seekable
  usa os mesmos offsets e tamanhos de entrada nas duas direções. O bit
  de checksum determina se há uma terceira palavra por entrada e
  `SEEK_DESCRIPTOR_UNSUPPORTED_MASK` mantém a rejeição existente dos
  sete bits inferiores. [Especificação Zstandard Seekable](https://github.com/meta/zstd/blob/dev/contrib/seekable_format/zstd_seekable_compression_format.md)
- Em Arch D, `ARCH_D_CHECKPOINT_COUNT_BYTES` e
  `ARCH_D_CHECKPOINT_CRC_BYTES` distinguem a contagem inicial do CRC
  final. A posição do CRC e os bytes cobertos pelo cálculo permanecem
  iguais. Os leitores Arch E e Arch E v2 mantêm limites locais para
  os trailers embutidos e o gravador v2 distingue os limiares de compressão
  do diretório e do índice. `CAPTURE_CHANNEL_SLOTS`,
  `CAPTURE_SESSION_UUID_BYTES` e as constantes de CRC no manifesto são
  reaproveitadas do formato LSREC. As asserções de tamanho em disco,
  as operações little-endian, as máscaras de UUID e a máscara
  hexadecimal de seleção integral de canais permanecem explícitas.
- A abertura e a navegação do replay DRC usam
  `DRC_DISPLAY_FRAME_MAX_SAMPLES`. A visão geral LSREC tem o teto
  `REPLAY_OVERVIEW_MAX_BINS`. O lote do CSV de sessão inteira usa
  `FULL_REPLAY_EXPORT_CHUNK_SAMPLES`, com tamanho próprio distinto do
  default do exportador. O intervalo de progresso permanece junto à
  chamada do Qt.
- As esperas por saída do worker, liberação do banco e conclusão do
  streaming representam condições distintas. Os atrasos de escrita de
  faixa e leitura de seu ACK pertencem à fixture. Os limites esperados
  em nanossegundos continuam nas asserções. O índice
  `after-layout-replay-merged-usb-bytes.tsv` marca por posição
  251 diagnósticos em bytes TX e 188 em bytes RX de listas puramente
  literais em transações USB. Esses bytes continuam independentes dos
  opcodes e dos estados da implementação.

Os contêineres C, D, E e E v2 produzidos com os dois arquivos `.cpp`
originais do Git e com os revisados foram idênticos para o mesmo
LSREC de entrada em 16 casos. A comparação incluiu Float32 e ADC
bruto, quatro canais com máscara não contígua, palavras ADC residuais
no sinal bruto e dois tamanhos-alvo de chunk. Os hashes estão em
`experimental-layout-byte-check.log`. As suítes completas aprovaram
486 casos no Qt, com dois AMR opcionais pulados, e 345 no headless.
Os logs estão em `ctest-layout-replay-*.log`.

## Geometria e cadência do corpus de compressão

O arquivo `lsrec_corpus.cpp` passou de 72 para 53 diagnósticos neste
recorte. Os índices de início do dwell, da centelha e da oscilação
determinam trechos da forma de onda sintética de ignição. A duração da
centelha é a diferença dos limites em amostras convertida para
`double` antes da divisão. O CKP mantém 60 posições por volta e 58
dentes, e o CMP tem limites de pulso próprios. A cadência Roll insere
uma amostra adicional a cada três blocos. Os dois valores de 500
amostras designam o tamanho de bloco do cenário Triggered médio e o
piso do cenário cheio, respectivamente. Os coeficientes das formas
de onda, a semente, o UUID da fixture e os parâmetros do SplitMix64
permanecem junto ao código correspondente.
[Corpus sintético](../benchmarks/lsrec-compression.md#32-corpus-sintético-determinístico)

Na comparação com o código do Git, os 72 LSREC cobriram 12 sinais,
dois formatos de amostra e três cadências. A comparação confirmou
igualdade de bytes após normalizar os horários de parede de abertura
e fechamento do gravador e recalcular seus CRCs. Os CRCs originais
do cabeçalho e do trailer foram verificados separadamente. Os 24
testes de compressão e recuperação passaram nos dois builds. Os
logs estão em `synthetic-corpus-byte-check.log` e
`ctest-corpus-*.log`.

## Escalas de apresentação e corpus analítico

| Arquivos do grupo | Diagnósticos antes → depois |
| --- | ---: |
| `oscilloscope_controller.cpp` e `acquisition_session.cpp` | 56 → 40 |
| `corpus_signals.hpp` | 59 → 35 |

- `MAX_HISTORY_BYTES` é o teto compartilhado entre as duas validações
  de histórico do serviço e a interface. A comparação no Qt continua
  assinada e a validação de aquisição mantém o tipo de cada argumento.
  A lista de taxas USB reaproveita `PEAK_RATE_PRE_TRIGGER_PERCENT`
  para a taxa de 2,4 MSa/s. O filtro usa o código de taxa, que é o
  primeiro da lista atual. [Serviço e histórico](local-service.md)
- `REPLAY_ADVANCE_INTERVAL_MS` e `SIMULATION_REFRESH_INTERVAL_MS`
  distinguem os timers. Os fatores e limiares das escalas de tempo
  e frequência continuam em `float`. A precisão da indicação de
  tempo em s, ms e µs permanece separada da precisão das frequências
  em kHz e MHz.
- O corpus analítico reúne a quantização de seis geradores em
  `fixture_adc_code`. `FULL_SCALE_V`, `MIN_SIGNED_ADC_CODE` e
  `MAX_SIGNED_ADC_CODE` pertencem ao modelo sintético do teste.
  O helper mantém `float` ou `double` conforme o gerador e as
  fórmulas analíticas e os valores esperados continuam independentes.
  Os vetores de tensão e ADC e os valores esperados de sete
  cenários coincidiram byte a byte. O hash está em
  `analytical-fixture-byte-check.log`.

Na revisão do corpus, os sete testes `BehaviorCorpusTest` passaram
em cada build. As suítes completas nos binários atualizados aprovaram
486 casos no Qt, com dois AMR opcionais pulados, e 345 no headless.
Os logs estão em `ctest-analytical-fixture-*.log` e
`ctest-presentation-fixture-all-*.log`.

## Extremos, níveis e validade das medições

Os cinco arquivos deste recorte passaram de 53 para 30 diagnósticos.

- `RETAINED_EXTREMA_PER_SIDE` dá a dimensão das duas listas de cinco
  extremos de PreMeas. As sentinelas são os limites de `int16_t`.
  A inserção mantém os índices explícitos e o preenchimento de
  séries curtas usa a dimensão do vetor. A fórmula e o argumento
  padrão de CalVpp permanecem junto à evidência. O argumento pode
  receber outro divisor, como no probe da DLL.
  [Estruturas da DLL](../reverse-engineering/data-structures.md)
  [Corpus de comportamento](../reverse-engineering/behavior-corpus.md)
- `HISTOGRAM_BINS` une as matrizes, a largura de bin e o último
  índice de Vtop/Vbase. O limiar de excursão do histograma mantém
  o tipo `float`. O limiar de tempo em `SampleBatch` é `double`
  e compara Vtop − Vbase em um trecho contínuo. Em `SignalProcessor`,
  o limite para subida, descida e pulso opera sobre Vmax − Vmin
  e preserva a aceitação no limiar. As condições de overshoot que
  usam extremos e histograma mantêm seus próprios valores.
- `SAMPLE_SNAP_FRACTION` pertence à interpolação do cursor. O
  cálculo de 1/Δt usa `MIN_RECIPROCAL_DELTA_SECONDS`. No modo XY,
  `MIN_PHASE_CONTIGUOUS_POINTS` exige uma sequência válida e
  `MIN_PHASE_CENTERED_SUM_OF_SQUARES` protege a correlação com as
  somas centradas sem normalização. `MIN_DIVISOR_MAGNITUDE`
  representa a tolerância absoluta do denominador no canal
  matemático. O critério experimental para a escolha dessas
  tolerâncias continua sem evidência localizada.
  [Cursores](cursor-system.md)
  [Modo XY](xy-mode.md)

O probe comparou com o Git as listas de extremos para séries de 0 a
10 amostras e as saídas de tensão, temporização, cursor, XY e divisão
em torno dos limiares. Os valores e indicadores de validade
serializados coincidiram byte a byte. O hash está em
`dsp-measurement-byte-check.log`.

As suítes completas aprovaram 486 casos no Qt, com dois AMR
opcionais pulados, e 345 no headless. No headless,
`RecordingStallTest.StallDropsTerminalGap` atingiu o timeout na
primeira execução e passou na reexecução. Os logs estão em
`ctest-dsp-measurement-*.log`.

## Temporização e unidades dos benchmarks de gravação e IPC

Os dois executáveis passaram de 44 para 12 diagnósticos nos arquivos
principais. `FILETIME_HIGH_WORD_BITS` descreve a composição do
contador do Windows. `FILETIME_TICKS_PER_SECOND` converte unidades
de 100 ns. `BYTES_PER_MIB` unifica a escala de vazão e memória.
[GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes#remarks)

O benchmark de gravação reaproveita `CAPTURE_CHANNEL_SLOTS` e calcula
a taxa em Hz com `aggregate_sample_rate_hz` e o mesmo código entregue
ao simulador. A reserva de 60 medições por segundo é uma estimativa
de capacidade para os vetores de latência. O benchmark IPC mantém
limites separados para criação do processo e conexão ao socket e
nomeia a espera de aquecimento e as cadências de polling e push.
As frações P50, P95 e P99 ficam junto dos rótulos e dos cálculos de
percentil. Os índices de argumentos permanecem na ordem do uso
documentado.

A gravação simulada com sincronização ao fechar verificou a
integridade de 51 blocos no Qt e 52 no headless. O executável IPC em
Windows produziu 20 quadros em polling e 11 em push, com quatro
canais e um segundo por execução. Os logs estão em
`bench-units-smoke-*.log`.

## Fontes persistidas dos cursores e curvas RFC

- `CursorEngine::MATH_SOURCE_INDEX` e `REFERENCE_SOURCE_INDEX`
  representam os valores persistidos de MATH e REF. A seleção,
  o carregamento da sessão e a atualização de uma referência
  observam os mesmos índices. O identificador de canal do relatório
  é um campo independente. Os três arquivos de implementação de
  cursores e sessão passaram de 30 para 24 diagnósticos neste recorte.
  Os 32 testes de cursor, sessão, matemática e smoke passaram.
  [Cursores e fontes](cursor-system.md)
- A exportação RFC usa o mesmo `zero_pos` do cabeçalho para quantizar
  cada amostra. A importação reaproveita os valores de
  `core::VoltageRange`, incluindo o fallback para códigos
  desconhecidos. As conversões de mV e kV preservam a precisão
  `double` e o arredondamento antes da conversão para `int16_t`.
  Os cinco diagnósticos de `reference_trace.cpp` foram resolvidos.
  Os nove arquivos exportados para as três faixas e três unidades
  de tensão coincidiram byte a byte, incluindo as amostras nos limites.
  [Intercâmbio RFC](reference-trace-rfc.md)
- O índice `after-reference-rfc-merged-reviewed-assertions.tsv`
  confirma 70 operandos, 161 tolerâncias e quatro limites explícitos
  de comparações nos testes. A varredura usa as posições dos
  diagnósticos e reconhece separadores de dígitos do C++. Foram
  preservados os valores esperados independentes encontrados
  nesses seis arquivos.

Após a revisão RFC, as suítes aprovaram 486 casos no Qt, com dois
AMR opcionais pulados, e 345 no headless. O teste headless
`RecoveryInterruptionTest.StagingKillAndSafeRetry` deixou de
interceptar o staging na primeira tentativa e passou na reexecução.
As saídas estão em `reference-rfc-byte-check.log`,
`ctest-cursor-sources-qt.log` e `ctest-reference-rfc-*.log`.

## Geometria de renderização, fronteiras de chunk e códigos USB

| Arquivos do grupo | Diagnósticos antes → depois |
| --- | ---: |
| `waveform_scenegraph_item.cpp` e `waveform_view.cpp` | 120 → 60 |
| `lsrec_compression_test.cpp` | 196 → 190 |
| `packets.hpp` | 59 → 55 |
| `benchmark_pipeline.cpp` | 110 → 94 |

- No Qt Quick, os índices de REF, MATH e XY são derivados da posição
  inicial e da quantidade dos nós de canal. Os caminhos com e sem
  lacunas e o modo XY usam a mesma largura da curva. A largura das
  marcas de terra, suas dimensões e as três constantes de zoom
  têm funções próprias. A paleta RGB e as frações que desenham os
  eixos no centro permanecem visíveis no código de desenho.
  [Árvore de renderização](qt-quick-migration.md)
- No Widgets, os marcadores pentagonais de terra e trigger são
  espelhados com as mesmas dimensões. O limite de índice e a
  rotação de cor usam o tamanho dos respectivos contêineres.
  `TRACE_CLIPPING_MARGIN_PX` representa a margem vertical além
  do viewport. O probe com o Git comparou três imagens completas
  de Widgets e encontrou os mesmos bytes de pixels. Passaram
  sete testes de renderização, Quick, Widgets e relatório.
- As fixtures de compressão compartilham o tamanho-alvo de chunk
  nas arquiteturas C, D e E do mesmo ensaio. O início da leitura
  de bytes é calculado em relação à fronteira que deve cruzar.
  A asserção de comprimento continua com o valor esperado explícito.
  O bloco grande usado para forçar a divisão tem sua própria
  contagem de amostras por canal. Os 22 testes de compressão
  passaram em cada build.
- Para o comando AB, `MAX_TRIGGER_DAC_CODE` une o limite da
  conversão nominal ao da conversão calibrada, com os tipos
  originais nas comparações. Em E6, `TEMPERATURE_ADC_WORD_BYTES`
  liga tamanho e decodificação, e o ADC interno mantém escala e
  tensão de referência próprias. A média ainda usa divisão
  inteira. Os coeficientes da segunda etapa permanecem junto à
  fórmula de temperatura registrada na DLL. O probe comparou
  pacotes AB e resultados E6 com os produzidos pelo Git. Os
  bytes coincidiram para 65.536 padrões de resposta de temperatura
  e uma varredura de níveis nos limites das três faixas do DAC.
  [Protocolo USB](../reverse-engineering/usb-protocol.md)
- No benchmark de pipeline, o passo de sondagem, a reserva no fim
  da gravação, o comprimento em amostras e a largura de exibição
  descrevem parâmetros distintos da busca. A reserva do pool
  é por canal, enquanto a contabilidade de bytes mede dois vetores
  reciclados. A taxa do histórico determina tanto os metadados
  quanto o passo de tempo. Nos perfis Float32 e Raw16, a comparação
  com o Git confirmou os mesmos contadores de iterações, operações,
  bytes e amostras nos dois passes de busca, no pool e na ingestão.
  Os dois perfis passaram em Qt e headless.
  [Benchmark de pipeline](performance-baseline-and-profiling.md)

As suítes completas passaram 486 testes no Qt, com dois AMR opcionais
pulados, e 345 no headless. `RecordingStallTest.StallDropsTerminalGap`
atingiu o timeout, falhou na tentativa seguinte e passou na terceira.
Em execução isolada, passou três vezes consecutivas. Os logs estão
em `ctest-waveform-fixtures-usb-*.log` e
`ctest-waveform-fixtures-stall-isolated.log`. Os probes gravaram
`waveform-render-byte-check.log`, `usb-dac-temperature-byte-check.log`
e `pipeline-workload-comparison.json`.

## Preferências, sessões e cenários de interface

- `MIN_GRID_INTENSITY`, `MAX_GRID_INTENSITY` e
  `DEFAULT_GRID_INTENSITY` descrevem o mesmo controle na sessão,
  nas preferências e no renderizador. O teto do componente alfa e
  a tolerância de atualização do controle têm papéis distintos.
- A máscara padrão da sessão estabelece quais canais estão ativos
  no documento, como a máscara inválida é reposta e como o serviço
  recebe o reset. O índice padrão da base de tempo e sua faixa
  pertencem ao campo persistido. O relatório deriva seu limite do
  tamanho da tabela que realmente indexa. A sessão reaproveita o
  código principal de 200 kSa/s e os limites e valores padrão de
  `FftProcessor`. O número do JSON continua validado como `double`
  antes da conversão para `int`.
- A geometria inicial da janela continua explícita na configuração.
  As dimensões mínimas aplicam-se somente aos valores restaurados.
  O documento de fábrica mantém o padrão digital de D0 e usa a
  contagem persistida para reservar e preencher suas posições. O
  reset do editor usa o padrão existente de `make_square_wave()`,
  que também gera o complemento em D1.
  [Persistência e migração](session-persistence-and-migration.md)
- No teste do serviço local, o prazo da condição, o intervalo de
  polling e a espera de detecção de requisição indevida são medidas
  separadas. A janela de inicialização do daemon e cada tentativa
  de conexão do cliente também permanecem distintas. O orçamento
  da requisição de teste reaparece na resposta simulada, e o limite
  esperado continua explícito na verificação. O arquivo passou de
  179 para 169 diagnósticos.
- O smoke Quick reaproveita os tamanhos de viewport de 800×480 e
  1024×600 dentro dos cenários que compartilham a mesma geometria.
  A espera por `frameSwapped` e a espera por dimensões da janela
  representam etapas diferentes do layout. O arquivo passou de
  416 para 390 diagnósticos. O índice
  `after-session-fixtures-merged-reviewed-color-components.tsv`
  registra 63 componentes de paleta preservados em chamadas
  `QColor` com argumentos puramente literais.

Na comparação com o Git, 446 resultados JSON coincidiram, incluindo
o documento padrão com timestamp fixado, as validações nos limites
e os textos de aviso. As suítes completas passaram 486 testes no Qt,
com dois AMR opcionais pulados, e 345 no headless. O teste headless
`CaptureRecordingTest.IdleQueueFlush` passou na reexecução e em três
execuções isoladas consecutivas. Após a revisão das fixtures, passaram
16 testes de Qt, incluindo sessão,
serviço local e os dois caminhos de smoke. As evidências estão em
`session-preferences-byte-check.log`, `ctest-session-preferences-*.log`
e `ctest-qt-session-fixtures.log`.

## Canais do serviço e fixtures de integridade e fila

- `ANALOG_CHANNEL_SLOTS` mantém oito posições analógicas
  na configuração binária, na prévia e na adaptação para a
  interface. A validação de entrada usa o intervalo dos próprios
  campos de um byte. O intervalo de máscara permanece 1–255.
  A fonte 0 significa primeiro canal ativo e os índices 1–8
  designam entradas explícitas. A interface e o serviço usam
  `TriggerSettings::MAX_PRE_TRIGGER_PERCENT`. A regra fixa de 50%
  para a taxa de pico permanece ligada ao protocolo USB.
  [Contrato do serviço](local-service.md)
- A comparação com o Git cobriu 3.600 combinações de máscara,
  taxa, fonte, pré-trigger e chaves de configuração por canal.
  Houve 216 configurações aceitas na adaptação para o RPC.
  Os resultados de aceitação, os bytes codificados, o JSON de
  retorno e as duas prévias (com e sem análise) coincidiram.
  O hash está em `rpc-channel-contract-byte-check.log`.
- As fixtures LSREC calculam onde adulterar um payload, inverter
  o timestamp do segundo bloco e remover o terceiro bloco
  a partir dos tamanhos independentes do cabeçalho de arquivo
  e de bloco. Os tamanhos de 64 e 36 bytes e o prefixo de
  60 bytes do CRC são verificados por asserções de compilação.
  O CRC de referência conserva o polinômio explícito. Os bytes
  de corrupção e a versão rejeitada permanecem como dados
  da fixture. O arquivo passou de 65 para 48 diagnósticos.
  [Layout LSREC](recording-format.md)
- As fixtures de fila distinguem o intervalo do lote sintético,
  o polling do sink bloqueado, o atraso da prévia, a espera de
  trim e o prazo de bloqueio do produtor. Os valores esperados
  nas asserções de ordem, tempo e descarte permanecem independentes.
  O arquivo passou de 55 para 43 diagnósticos.

As suítes completas após a atualização dos contratos aprovaram
486 testes no Qt, com dois AMR opcionais pulados, e 345 no headless.
Em cada build, passaram 21 testes de integridade LSREC e 19 testes
da fila. As saídas estão em `ctest-rpc-channel-contract-*.log`,
`ctest-lsrec-layout-fixture-*.log` e
`ctest-queue-timing-fixture-*.log`.

## Layout AMR, faixa do ADC e geometria dos padrões digitais

- O leitor AMR, o gravador em memória e o exportador em fluxo
  reaproveitam a assinatura Float32, a posição dos dois campos
  de contagem e o início dos pares de escala. O leitor mantém a
  assinatura bruta e o divisor AMR próprios. As verificações
  de tamanho confirmam as assinaturas de 20 bytes e as larguras
  de Float32 e Float64 usadas pelo formato. Os 12 diagnósticos
  nos headers antigos foram substituídos por três diagnósticos
  nas asserções de layout. A comparação com o Git confirmou
  equivalência em 16 arquivos Float32, nas conversões ADC e em
  todos os prefixos truncados exercitados. Também coincidiram
  12 exportações em fluxo com seleções distintas de canais.
  [Formato AMR](../reverse-engineering/waveform-formats.md)
- Os testes do parser montam exemplos manuais com os offsets em
  bytes, assinaturas e larguras dos campos no próprio arquivo de
  teste. A fixture RawAdc inclui os códigos 0, 2.047 e 4.095 com
  resultados em volts independentes. Os casos para arquivos de
  fornecedor preservam as contagens de pontos lidas das amostras.
  Esses valores continuam independentes das constantes de layout
  compartilhadas entre o parser e os gravadores.
- `core::MAX_RAW_ADC_CODE` representa o teto de 12 bits da
  amostra bruta. A transformação inversa, a validação dos
  extremos e os caminhos de gravação LSREC e Arch E v2
  reaproveitam o mesmo limite. O leitor LSREC deriva dele
  o maior byte alto permitido, tanto para dados Raw16 quanto
  para as palavras ADC residuais. A máscara de bits e a
  ordem dos bytes continuam explícitas.
  [Formato de captura](recording-format.md)
- No gerador, os oito slots derivam da largura do byte de
  posições. A validação do modelo centraliza as configurações
  permitidas de três, cinco e oito trilhas. As rodas CKP
  distinguem as posições por volta dos dentes ausentes.
  A geometria angular e a conversão RPM reaproveitam a contagem
  de voltas, e o número de passos do motor acompanha as tabelas
  de estados. Os presets do editor usam os defaults existentes
  quando correspondem exatamente à configuração canônica.
  Os dois arquivos passaram de 49 para oito diagnósticos.
  A comparação de 2.956 padrões confirmou os mesmos estados,
  tempos, decisões de validade e bytes de temporização.
  [Gerador digital](digital-pattern-generator.md)
- O índice `after-amr-adc-generator-merged-reviewed-layout-assertions.tsv`
  registra 22 diagnósticos de tamanhos e um de posição de campo
  preservados em asserções diretas de compilação. Os valores
  esperados continuam independentes dos tipos verificados.

As suítes completas da revisão AMR e ADC passaram 486 testes no
Qt, com dois AMR opcionais pulados, e 345 no headless. O teste
`BlockPoolTest.AcquisitionHistoryConcurrency` passou na reexecução
e em três execuções isoladas consecutivas. Após a revisão do
gerador, passaram 21 testes no Qt e dois no headless. As evidências
estão em `amr-layout-byte-check.log`, `amr-stream-byte-check.log`,
`generator-geometry-byte-check.log`, `ctest-amr-raw-adc-*.log`
e `ctest-generator-geometry-*.log`.

## CLI e backend simulado

- A CLI reutiliza `protocol::ANALOG_INPUT_CHANNELS` na seleção de
  canais e `DigitalPatternModel::kDefaultSpeedUs` no ensaio do gerador.
  Os percursos de aquisição e CSV usam a extensão dos respectivos
  buffers. Os valores dos presets da CLI continuam explícitos em
  constantes locais, com frequência em Hz e rotação em RPM.
- Os limites de duração da captura, a duração padrão do ensaio e a
  tolerância em volts do sparkline ganharam nomes locais. As larguras
  de coluna definem também os separadores de 68 e 94 caracteres.
  A capacidade da consulta do executável preserva as 32.768 unidades
  `wchar_t` reservadas pela CLI.
  [Caminhos estendidos no Windows](https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation)
- O simulador usa a extensão dos buffers para percorrer ou validar
  canais, o limite de posições do editor digital também usado no
  backend USB e os identificadores padrão de `DeviceInfo`. Nomeia
  ainda os passos de frequência e amplitude por canal, a semente
  do ruído e o duty cycle do pulso. A espera Win32 conserva a contagem
  assinada em unidades de 100 ns, o arredondamento para cima e a
  sinalização de parada. Os coeficientes da onda triangular e do
  dente de serra permanecem junto às equações.
  [SetWaitableTimer](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-setwaitabletimer)
- Os diagnósticos nos dois arquivos passaram de 62 para três. As
  compilações Qt e headless passaram e o CTest passou 43 e 21
  testes, respectivamente. Treze comparações antes e depois
  cobriram cinco entradas inválidas, cinco presets com readback,
  ajuda e duas capturas sintéticas. As capturas verificaram os
  limites de canais e duração, as colunas e os separadores e as
  primeiras 64 linhas de cada CSV. A contagem total de lotes depende
  do agendamento da captura. Evidências em `ctest-cli-sim-*.log`,
  `after-cli-sim-targeted.log` e `cli-sim-comparison.log`.
- Os testes do simulador mantêm como valores independentes o VID e o
  PID expostos, os 4.000 pontos do disparo único e os 16 pontos do
  arquivo `triangle.amr`. O teste de FFT conserva o tom de 1 kHz
  e os 4.096 pontos da transformada como parâmetros do ensaio. A
  janela de 4 a 6 Vpp verifica a saída sintética padrão. Os 120 ms
  de observação do streaming e as cinco reinicializações espaçadas
  por 20 ms pertencem aos cenários de teste. O teste de Roll continua
  com limites independentes para cadência e latência de parada.

## Lotes de amostras e estatísticas

- `SampleBatch::CHANNEL_SLOTS` é a extensão comum dos campos em
  memória para amostras brutas, valores em volts, transformações e
  defasagens. A conversão percorre a extensão do array de entrada.
  O ensaio de comparação verifica os quatro tipos originais de
  `std::array` com asserções de compilação independentes.
- `ADC_SATURATION_MARGIN_CODES` registra a margem simétrica de
  dez códigos em torno de 0 e do limite de 12 bits já representado
  por `MAX_RAW_ADC_CODE`. O critério continua inclusivo em 10
  e 4.085. A justificativa experimental para escolher dez códigos
  permanece desconhecida.
- Os vetores de cruzamentos compartilham a mesma estimativa para
  reserva inicial. Os termos representam dez amostras por borda,
  uma folga de 16 entradas e um teto inicial de 512 entradas. A
  escolha histórica desses parâmetros permanece desconhecida.
  A divisão por três permanece explícita na integração quadrática
  do segmento linear para o RMS de ciclo. São os dois diagnósticos
  restantes em `samples.hpp`, que tinha 15 antes desta rodada.
- A comparação antes e depois confirmou todos os 65.536 valores
  representáveis pelo tipo de amostra para o critério de saturação
  e os vinte resultados de medição e sinalizadores em 720 sinais
  e condições, incluindo janelas ao redor do teto da reserva,
  lacunas e base de tempo desconhecida. A saída hexadecimal de
  ponto flutuante coincidiu integralmente. Após a recompilação,
  passaram 486 testes no Qt, com dois AMR opcionais pulados, e
  345 no headless. A verificação final das comparações de canal
  do simulador preservou a promoção para `int` e passou dez
  testes no Qt e nove no headless. Evidências em
  `sample-statistics-comparison.log`, `ctest-sample-statistics-*.log`
  e `ctest-cli-sim-integral-*.log`.

## Exportação e perfis de ponta DRC

- `ScopeDrcWaveform::CHANNEL_SLOTS` representa os oito slots da
  tabela de pontas e dos registros de trigger por canal. Os
  limites dos índices de escala vertical e de base de tempo
  acompanham `scope_vertical_factors` e `scope_seconds_per_division`,
  com os mesmos tipos usados antes na comparação.
- `FIRST_CURRENT_PROBE_INDEX` separa os perfis em volts (0–5)
  dos perfis em amperes (6–11). `CONFIRMED_PROBE_COUNT` limita
  tanto a leitura para exibição quanto a exportação. Os índices
  12 e 13 têm fatores na tabela original do Scope sem unidade
  confirmada para DRC e continuam sendo recusados. A fórmula
  nominal publicada manteve os seus coeficientes explícitos nesta etapa.
  [Formatos legados](../reverse-engineering/legacy-formats.md)
- A exportação nomeia o buffer de escrita de 64 KiB, a linha
  de 256 bytes e os sete bytes reservados após os números. A
  reserva abrange a unidade, os separadores, os dois indicadores
  de lacuna da exportação de sessão e a quebra de linha nas duas
  modalidades. Os deslocamentos de 8 e 16 bits continuam explícitos
  nas duas expressões de decodificação little-endian. São os dois
  diagnósticos restantes nos arquivos do leitor DRC, que somavam
  onze ocorrências antes desta rodada.
- `ScopeDrcAcquisitionVariants` mantém a construção dos oito casos
  de trigger e FFT independente do leitor. `ScopeDrcStream` mantém
  as posições binárias da fixture e o limite exercitado de 8.193
  amostras, que atravessa a divisão em lotes e chega ao canal 8.
  Os testes de recuperação preservam quadros, lacunas e verificações
  de publicação como resultados esperados próprios da fixture.
- As compilações Qt e headless passaram onze testes cada. Uma
  comparação de três gravações de referência e quatorze fixtures
  sintéticas, em modo segmento e sessão, confirmou 30 CSVs com
  o mesmo SHA-256. As quatro exportações dos perfis sem unidade
  confirmada falharam da mesma forma e sem publicar arquivo.
  As fixtures aceitas percorrem os nove índices verticais, os
  4.096 códigos ADC assinados e os extremos de `int16_t`.
  Evidências em `ctest-drc-contract-*.log`,
  `after-drc-contract-targeted.log` e `drc-contract-comparison.log`.

## Diagnóstico USB e resposta de versão ARM

- `ARM_VERSION_REPLY_BYTES` é o tamanho da resposta `E9` em
  bytes e é compartilhado pelo decodificador, pelo backend e pelo
  diagnóstico. A capacidade da leitura permanece a do pacote bulk
  do instrumento (`USB_BULK_PACKET_BYTES`). O timeout de 500 ms
  do diagnóstico foi preservado. Os testes USB mantêm a sequência
  `E9` e o valor recebido de versão como expectativas independentes.
  [Captura física USB](../reverse-engineering/usb-physical-capture-analysis.md)
- O filtro de enumeração reaproveita `UsbTransport::VENDOR_ID` e
  `UsbTransport::PRODUCT_ID`. A aceitação adicional de `0x1008`
  continua no diagnóstico, no INF do projeto e na regra udev. A
  origem desse PID permanece sem confirmação e os prefixos PnP
  e as mensagens de texto preservam a grafia original.
  [Registro de procedência](../licenses/provenance.md)
- Os buffers de propriedades e serviço PnP mantêm 512 unidades
  `wchar_t` e 256 bytes, respectivamente. Não há evidência de que
  representem limites das APIs do Windows. As larguras do relatório
  em texto passam a ser nomeadas e o recuo acompanha as duas colunas.
  A máscara hexadecimal `0x07ff` permanece visível onde são extraídos
  os bits 10 a 0 do tamanho do pacote no descritor USB. É o único
  diagnóstico restante em `librescope_doctor.cpp`, ante 13 antes
  desta rodada.
  [Descritor de endpoint USB](https://learn.microsoft.com/windows-hardware/drivers/usbcon/transfer-data-to-isochronous-endpoints)
- Passaram 52 testes direcionados no Qt e 52 no headless. No
  Windows, uma variante ligada ao mock do repositório comparou
  21 cenários nas saídas JSON e texto. Ela cobriu o PID adicional,
  um PID estrangeiro, os bits superiores do descritor e respostas
  de um, dois e três bytes. Os 42 pares coincidiram em código
  de saída, stdout e stderr. Três comparações dos binários de
  produção também coincidiram, incluindo diagnóstico passivo em
  texto e JSON e opção inválida. As suítes completas passaram
  486 testes no Qt, com dois AMR opcionais pulados, e 345 no
  headless. A suíte de mock baseada em
  `LD_PRELOAD` é Linux e a tentativa de consultar WSL nesta sessão
  recebeu acesso negado. Evidências em `ctest-doctor-numeric-*.log`,
  `doctor-numeric-comparison.log` e `doctor-numeric-passive.log`.

## Transporte USB e configuração de hardware

- `ITransport::DEFAULT_BULK_TIMEOUT_MS` registra os 1.000 ms
  das chamadas bulk sem prazo explícito, inclusive quando chamadas
  pelo tipo concreto do transporte físico, do mock ou do replay.
  `UsbDevice::DEFAULT_COMMAND_TIMEOUT_MS` registra separadamente
  os 500 ms da operação comando/resposta. Chamadas com prazo
  explícito continuam usando o valor do chamador.
- `FAILED_EXCHANGE_OUT_FLAG` e `FAILED_EXCHANGE_IN_FLAG` nomeiam
  os bits de direção do estado interno de erro. O opcode ocupa o
  byte baixo da mesma palavra atômica. `UsbReplayTest` verifica
  falhas na escrita `C7`, na resposta de drenagem e na leitura `A6`,
  além da limpeza do estado ao reabrir o backend.
- A configuração confirmada pelo backend usa
  `protocol::CHANNEL_SETTINGS_COMMAND_BYTES`, o mesmo tamanho
  que os codificadores A2 e AA obtêm do opcode e dos oito canais.
  A validação de trigger nomeia o limite em porcentagem. A
  temporização e os comandos de ativação e parada do gerador
  continuam enviando oito trilhas, uma por bit do byte de posições.
  Os testes de replay e do gerador verificam esses comandos.
- `SERIAL_DESCRIPTOR_BUFFER_BYTES` é a capacidade de consulta de
  256 bytes. A validação mantém as duas fronteiras ASCII em
  hexadecimal, de `0x20` a `0x7e`. A comparação antes e depois,
  com libusb simulado, verificou os prazos padrão das chamadas via
  interface e via tipo concreto, um prazo explícito, todos os
  256 valores de byte e um descritor com capacidade completa.
  Evidências em `usb-transport-contract-before.log` e
  `usb-transport-contract-after.log`.
- As máscaras `0xf0` e `0x0fff` continuam visíveis na validação
  do nibble alto e na extração da cauda ADC. A condição de seis
  lanes na taxa de pico possui evidência independente da máscara.
  `0x0BB0` continua explícito no caminho de quarentena devido à
  interpretação incompleta do pacote observado. O valor inicial
  de 50 µs do período armazenado permanece no campo privado. As
  comparações com esse campo só ocorrem depois de confirmar uma
  configuração, quando o valor já foi substituído pelo solicitado.
  A análise direcionada desses cinco arquivos passou de 28 para
  oito diagnósticos.
  [Captura física USB](../reverse-engineering/usb-physical-capture-analysis.md)
- As compilações e suítes completas passaram em ambas as
  configurações no Windows. Foram 486 testes com Qt, com dois
  AMR opcionais pulados, e 345 em headless. Evidências em
  `ctest-usb-transport-numeric-*.log` e
  `after-usb-transport-numeric-targeted.log`.

## Relatórios e formatação do canal matemático

- Os formatadores nomeiam os limiares de seleção de unidade e
  os fatores de conversão. O relatório conserva `double`, a
  abreviatura `µs` e duas casas em nanossegundos e hertz. O canal
  matemático conserva `float`, `us` e uma casa para essas duas
  unidades. O limiar para exibir zero no relatório aplica-se ao
  valor na unidade recebida. A passagem para mV continua limitada
  a valores em volts com magnitude inferior a 0,1 V.
- A renderização nomeia os fundos de área útil, as cores de
  referência e as larguras de traço. Os componentes das cores
  continuam expressos em hexadecimal. O amarelo brilhante usa
  a mesma regra para o traço e a legenda. A transformação de ciano
  permanece restrita ao traço. A transparência da legenda e suas
  distâncias em pixels continuam específicas do gráfico.
- `MathEngine` reutiliza `SampleBatch::CHANNEL_SLOTS` na validação
  dos índices de entrada. A tabela de medições do relatório deriva
  sua extensão do array de canais do próprio relatório. As duas
  unidades passaram de 62 diagnósticos para zero. Foram preservados
  os valores esperados e as fixtures dos testes de renderização.
- A comparação cobriu 32 imagens raster e 32 relatórios HTML
  completos, incluindo o PNG embutido. O conteúdo coincidiu nas
  variantes escura e de impressão, nas fronteiras de unidade e
  com sinais longos, lacunas, referência e recorte. No canal
  matemático, as oito entradas de seleção de canais e as 30 linhas
  de medidas também coincidiram. A suíte Qt passou 486 testes e
  pulou dois casos opcionais com arquivos AMR. Evidências em
  `report-palette-comparison.log`, `math-display-comparison.log` e
  `ctest-report-math-display.log`.

## Fixtures binárias AMR, RFC e DRC

- Os testes AMR compartilham os offsets dos campos de contagem e
  as duas assinaturas escritas à mão. Cada fixture preserva o
  layout definido no próprio teste, com máximos e mínimos seguidos
  das amostras por canal. Os arrays locais definem a quantidade
  de bytes copiados. As asserções continuam com as tensões, os
  códigos ADC convertidos e as contagens esperadas independentes.
- A fixture RFC usa a contagem e o ponto zero do cenário para
  dimensionar e gerar as amostras. O cabeçalho binário esperado
  e a expressão que especifica o tamanho em bytes continuam no
  teste. As fixtures DRC dão nomes às regiões de metadados e às
  posições dos canais extremos. Os registros de onda continuam
  como bytes escritos à mão, inclusive o comprimento que força
  a leitura de um segundo lote e a amostra alterada no segmento 10.
- Os 66 diagnósticos mantidos nesses arquivos correspondem a
  conteúdo de fixtures. Incluem tamanhos e bytes malformados em
  AMR e RFC, parâmetros dos sinais senoidais, padrões de trilhas
  e palavras hexadecimais do SQU, valores de entrada do TSV,
  posições e bytes SET, configurações de sessão deliberadamente
  distintas e valores dos casos de trigger, FFT e recuperação DRC.
  Os índices e tolerâncias usados nas asserções também ficaram
  independentes dos leitores e gravadores.
- Em 11 testes instrumentados, 19 entradas AMR, RFC e DRC
  coincidiram byte a byte antes e depois. As compilações Qt e
  headless passaram 26 testes direcionados cada, incluindo as
  amostras AMR de fornecedor disponíveis. A análise direcionada
  dos dois arquivos caiu de 135 para 66 diagnósticos. Evidências
  em `legacy-fixtures-comparison.log`, `ctest-legacy-fixtures-*.log`
  e `after-legacy-fixtures-targeted.log`.

## Fixtures de replay indexado LSREC

- O gerador de lotes de teste nomeia a contagem padrão, a taxa de
  amostragem, o início do relógio do host e os passos de tempo.
  A janela com lacunas reaproveita a cadência sintética do host.
  Seus parâmetros de entrada identificam o início e tamanho da
  janela, o tamanho do bloco e o ponto de corte do CSV. As posições
  esperadas das lacunas e os timestamps calculados nas asserções
  continuam explícitos.
- Os cenários de busca, cache, envelope e rotação nomeiam a carga
  de trabalho, os passos determinísticos das buscas, os limites de
  bytes e a decimação. Os offsets, extremos, lacunas e contagens de
  cache esperados permanecem independentes do código do leitor.
  O comentário do teste de memória agora descreve o teto de cache
  de 32 MiB que o teste verifica.
- Os 35 diagnósticos restantes incluem o coeficiente da onda
  sintética, as amplitudes e posições dos picos, os índices que
  cruzam fronteiras de blocos, os parâmetros ADC e da transformação
  por canal, a cauda ADC do caso de cache parcial e o byte inválido
  do manifesto. O pequeno orçamento de 4.096 bytes do teste de
  extremos é uma condição isolada do cenário.
- Passaram 56 testes direcionados em cada configuração Windows.
  Os 20 testes de replay também passaram nas duas versões de uma
  compilação instrumentada. A comparação de 3.306.580 bytes
  confirmou os dados enviados aos gravadores, parâmetros de janela,
  alvos de busca e limites de cache monitorados. A análise direcionada
  passou de 85 para 35 diagnósticos. Evidências em
  `indexed-fixtures-comparison.log`, `ctest-indexed-fixtures-*.log`
  e `after-indexed-fixtures-targeted.log`.

## Fixtures de captura e rotação LSREC

- Os parâmetros da gravação de ida e volta nomeiam a taxa, o
  incremento de timestamp e a separação dos valores por bloco.
  Os valores esperados continuam explícitos nas asserções. Os
  cenários de recuperação nomeiam o tamanho da cauda truncada, a
  quantidade de amostras do bloco recuperado e a largura válida
  da varredura física. Os vetores de amostras, os extremos do ADC
  e os bytes de corrupção continuam como dados das fixtures.
- O preview bruto configura diretamente o canal 8. No preview
  de recuperação USB, a fixture nomeia a última sequência antes
  da perda, a sequência ausente e a primeira sequência recebida
  após a recuperação. As asserções continuam verificando 5, 6 e
  7 e o opcode `C7` de forma independente. Os timestamps e as
  durações de lacuna permanecem como entradas explícitas.
- Os testes de rotação nomeiam a cadência do lote sintético, a
  reserva de disco, os orçamentos por segmento, os prazos e os
  limites de tentativas para observar falhas em segundo plano.
  O caso de espaço insuficiente na troca de segmento mantém a
  quarta consulta de espaço como ponto de transição. As asserções
  preservam a contagem de sondagens, a ordem dos segmentos, os
  motivos de parada e a largura hexadecimal de CRC32.
- Passaram 54 testes direcionados com Qt e 54 em headless. A
  análise direcionada dos dois arquivos passou de 127 para 60
  diagnósticos. Os restantes incluem sinais sintéticos, o
  módulo ADC de 4.096 códigos, valores de calibração e modos de
  entrada, bytes inválidos e metadados próprios dos cenários.
  Nos 18 cenários determinísticos instrumentados, os 1.795.215
  bytes registrados coincidiram em ambas as versões. A comparação
  cobriu amostras e metadados de entrada, limites de rotação e espaço,
  chamadas ao preview e o prazo do cenário de rotação por duração.
  Evidências em `recording-rotation-fixtures-comparison.log`,
  `ctest-recording-rotation-fixtures-*.log` e
  `after-recording-rotation-fixtures-targeted.log`.

## Fixtures de codecs e fragmentação LSREC

- Três cenários de fragmentação compartilham a mesma fixture
  senoidal de quatro canais, 16.384 amostras por canal e semente 77.
  Os parâmetros de teste nomeiam a taxa e o alvo de 16 KiB. O pico,
  a cauda ADC e as corrupções continuam específicos de cada cenário.
  A contagem esperada de amostras do bloco íntegro permanece como
  referência independente no teste de reconstrução corrompida.
- Os dois geradores de dados de alta entropia usam a mesma operação
  xorshift64, mantendo as sementes, os deslocamentos e a máscara.
  O comentário da fixture Float32 registra que a máscara também
  permite valores não finitos. O tamanho do buffer aleatório e o
  alvo de chunk têm nomes próprios. A ida e volta dos codecs usa a
  mesma geometria de ignição para gerar e comprimir as amostras.
- Os testes de prazo distinguem o relógio do host e o timestamp
  do lote, nomeando as janelas de espera, a capacidade da fila e
  os orçamentos de cache. Os limites esperados, padrões Float32,
  CRCs, máscaras de canal e bytes usados para corromper arquivos
  continuam explícitos.
- A análise direcionada do arquivo passou de 190 para 147
  diagnósticos. Os 22 testes de compressão passaram nas duas
  configurações Windows. A compilação usada tem FLAC, zlib e
  LZMA opcionais desabilitados. Nos seis testes instrumentados,
  os 1.685.832 bytes registrados coincidiram antes e depois,
  incluindo amostras, buffers de alta entropia e alvos de chunk.
  Evidências em `ctest-codec-fixtures-*.log`,
  `after-codec-fixtures-targeted.log` e `codec-fixtures-comparison.log`.

## Fixtures de exportação em fluxo e preview

- As fixtures de streaming nomeiam a cadência dos blocos
  sintéticos, a posição de exportação, a quantidade de amostras
  e os limites de chunk. O caso de lacunas exercita a mesma
  segunda lacuna dentro de um chunk e no início do próximo.
  Os timestamps esperados, as linhas CSV e as máscaras de canal
  permanecem explícitos. A exportação legada começa um ponto
  após a lacuna no cenário que verifica esse limite.
- Os dois ramos do teste de cancelamento compartilham o callback
  que interrompe a exportação em 3.000 amostras. O tamanho do chunk
  continua em 500 amostras e os dois ramos verificam separadamente
  a preservação e a remoção do arquivo parcial.
- Os testes de preview nomeiam as extensões de entrada, os
  orçamentos de exibição, as sequências e o intervalo de nova
  tentativa. As asserções mantêm a posição esperada do trigger,
  os picos e a duração da janela. Os coeficientes sintéticos,
  valores não finitos, configurações de ponta e dados de conversão
  continuam explícitos nas fixtures apropriadas.
- A análise direcionada dessas duas unidades passou de 90 para
  46 diagnósticos. As compilações Qt e headless passaram 48 testes
  direcionados cada, incluindo as suítes de exportação, preview e
  replay indexado. Os 690.668 bytes registrados em dez cenários
  instrumentados coincidiram antes e depois, incluindo resultados
  CSV, AMR e TSV, estados de publicação e janelas de preview.
  Evidências em `ctest-export-preview-fixtures-*.log`,
  `after-export-preview-fixtures-targeted.log` e
  `export-preview-fixtures-comparison.log`.

## Fixtures de FFT e cursores

- Os testes de FFT nomeiam as dimensões da fixture arquivada, a
  região selecionada, os tamanhos de janela e as taxas de amostragem.
  O passo de 16 bytes e as 250 varreduras completas por banco
  de 4.000 bytes são definidos na fixture. Os coeficientes dos sinais,
  as relações harmônicas e as tolerâncias continuam explícitos.
- Os testes de cursores nomeiam frequência, amplitude, instantes de
  sondagem, posição da lacuna e condições da fixture do controlador.
  As asserções conservam os valores analíticos esperados e suas tolerâncias.
- O clang-tidy passou de 170 para 123 diagnósticos nas duas unidades.
  A compilação Qt e os 35 testes direcionados de FFT, cursores e DSP
  passaram. Evidências em `after-fft-cursor-fixtures-targeted.log` e
  `ctest-fft-cursor-fixtures.log`.

## Fixtures de DSP e canais matemáticos

- Os testes de pulso nomeiam o número de ciclos e a quantidade
  de amostras nos níveis alto e baixo. Nos casos que reservam
  espaço, a capacidade de 300 amostras vem da própria extensão da
  fixture. O ciclo de trabalho esperado continua explícito nas asserções.
  A fixture de períodos parciais distingue o tamanho da captura e do
  período, a duração do nível alto e os níveis do sinal. As sequências
  curtas para lacunas, bordas e frequências indisponíveis continuam visíveis.
- Nos canais matemáticos, os tons e amplitudes descrevem as entradas
  das operações, e as taxas de referência e de origem distinguem
  interpolação de cobertura insuficiente. O teste de overflow usa o
  mesmo divisor escalar e vetorial. Os resultados em watts, os índices
  esperados e os códigos inteiros da interface Qt permanecem explícitos.
  [Canais matemáticos](math-channels.md)
- A análise direcionada passou de 151 para 118 diagnósticos nas duas
  unidades. Passaram 41 testes Qt e 14 headless. A comparação com `HEAD`
  expandiu as 34 novas constantes após conferir os tipos dos literais,
  confirmou a capacidade calculada e verificou a correspondência dos
  tokens de código das fixtures. Evidências em
  `after-dsp-math-fixtures-targeted.log`,
  `ctest-dsp-math-fixtures-*.log` e `dsp-math-fixtures-source-comparison.log`.

## Padrões de aquisição, identificação USB e simulador

- `DeviceInfo` define os identificadores do Hantek 1008C e o transporte USB
  reutiliza os mesmos valores em `VENDOR_ID` e `PRODUCT_ID`. Os testes de
  identificação continuam com os valores esperados independentes.
  [Identificação USB](../reverse-engineering/usb-protocol.md)
- `TriggerConfig::DEFAULT_PRE_TRIGGER_PERCENT` reúne o padrão de 50% da
  configuração do dispositivo, do DTO de RPC e da consulta de taxas da
  interface. `PEAK_RATE_PRE_TRIGGER_PERCENT` continua a expressar a
  exigência de 50% para o modo de pico do hardware.
- As tabelas de faixa e taxa mantêm os pares explícitos de código e
  valor. A conversão e a excursão nominal da faixa de 20 V compartilham,
  cada uma, seu próprio valor entre o caso conhecido e o fallback. Os
  5,118 V da faixa de 2,5 V são o valor nominal existente, enquanto a
  multiplicação por 4.095 códigos resulta em 5,11875 V. O fallback de
  100.000 Hz para código de taxa desconhecido tem nome próprio.
- O simulador dimensiona seus arrays de configuração pelo número de
  posições de `SampleBatch` e nomeia a amplitude de uma configuração
  sintética padrão e o período inicial do gerador simulado.
- A comparação antes e depois cobriu todos os 256 valores do tipo de
  cada seletor nas três funções de conversão. Os 15.665 bytes da saída
  coincidiram, incluindo os valores padrão, tamanhos e alinhamentos.
  A compilação verificou os tipos dos campos. Uma segunda
  comparação confirmou o VID/PID e os 12 bytes serializados da
  configuração padrão do trigger. Evidências em
  `core-defaults-comparison.log` e `core-defaults-identity-wire-comparison.log`.
- As compilações Qt e headless passaram. O CTest passou 81 testes Qt
  e 76 headless nas suítes afetadas. A coleta integral registrou 15
  diagnósticos únicos a menos que a medição anterior, oito deles em
  `core/types.hpp`. Evidências em `build-core-defaults-*.log`,
  `ctest-core-defaults-*.log` e `after-core-defaults.log`.

## Canais do histórico e buffers de preview

- `history.block` e `history.range` validam a numeração de 1 a 8
  pelo `api::ANALOG_CHANNEL_SLOTS` antes de converter o número para
  índice. Os buffers de exibição, offsets e posições do encoder usam
  o limite do RPC, com uma asserção de compilação porque o laço que os
  preenche percorre as posições do lote de amostras.
- O limite de pontos do histórico mantém a reserva de 1.024 bytes
  por span para metadados e o custo conjunto de seis bytes de cada
  par float32 e raw16. A ordem do cálculo e o teto global do RPC
  permanecem iguais.
  [Contrato do serviço](local-service.md)
- A análise direcionada eliminou cinco diagnósticos únicos nos
  arquivos alterados. Passaram 25 testes Qt e 23 headless. A comparação
  antes e depois registrou 165.355 bytes idênticos para os 256 códigos
  de canal nos dois métodos de histórico, quatro casos de fronteira
  e três formatos de preview. Evidências em
  `after-history-preview-limits-targeted.log`,
  `ctest-history-preview-limits-*.log` e `history-preview-limits-comparison.log`.

## Conversão ADC dos perfis de sonda

- `CalibrationProfile` reutiliza `core::MAX_RAW_ADC_CODE` para saturar
  a conversão inversa e detectar limiares fora da faixa. A conversão
  inversa continua a limitar em `float` antes de truncar. A rotina de
  trigger verifica a faixa em `float` e aplica o limite em `long`
  ao resultado de `std::lround`.
- `NOMINAL_ZERO_ADC_CODE` reúne o zero nominal de 2.048 contagens no
  perfil padrão e em `make_nominal`. Os coeficientes de fábrica
  continuam vindo da tabela EEPROM e o formato da tabela continua
  explícito. O primeiro código permitido permanece `0` nas duas
  operações de saturação.
  [Calibração e sondas](traceable-calibration-and-probes.md)
- A comparação antes e depois cobriu 295.214 entradas finitas,
  incluindo os limites, valores entre códigos, três faixas, inversão,
  ambas as bordas e ganho zero com diferentes offsets. Coincidiram
  5.313.928 bytes de códigos, bordas, indicadores de saturação e
  níveis efetivos. Evidência em `probe-adc-limits-comparison.log`.
- As compilações Qt e headless passaram, e o CTest passou 82 testes
  Qt e 65 headless, incluindo perfis de sonda, calibração e replay
  USB. A coleta integral registrou a remoção dos cinco diagnósticos
  do header, com 290 emissões a menos. Evidências em
  `build-probe-adc-limits-*.log`, `ctest-probe-adc-limits-*.log` e
  `after-probe-adc-limits.log`.

## Layout SET e unidades da telemetria

- O leitor nomeia o prefixo de `0x24` bytes, a referência de canal
  em `0x22` e os offsets dos campos verificados no payload de
  26 bytes. A contagem fixa de oito registros integra o layout SET.
  A importação verifica em compilação que a sessão pode representar
  todos eles. A assinatura e os deslocamentos do little-endian
  permanecem explícitos, e os bytes após a seção ficam no stream.
  [Layout SET](../reverse-engineering/legacy-formats.md)
- A telemetria nomeia o intervalo mínimo de 1 ms e os divisores
  de 1.048.576 bytes por MiB e 1.000 amostras por kSa. O cálculo
  continua em `double`, incluindo a comparação inclusiva de tempo.
  Os rótulos históricos `MB` e `MB/s` continuam nas linhas da CLI.
- Passaram 47 testes Qt e 46 headless. A análise direcionada
  reduziu 13 diagnósticos únicos. A comparação registrou 28.182
  bytes idênticos em 494 casos SET e 21 casos de telemetria, com
  data de sessão fixa e tempos de teste abaixo, no limite e acima
  de 1 ms. Evidências em `after-set-telemetry-targeted.log`,
  `ctest-set-telemetry-*.log` e `set-telemetry-comparison.log`.

## Palavras do índice LSREC e identidade de sessão

- O índice usa a largura de `uint32_t` ao separar e recompor
  timestamps, offsets de arquivo e offsets de amostra. Os
  deslocamentos continuam em operandos `uint64_t` e a asserção de
  20 bytes de `StoredBlock` permanece explícita e independente.
- As leituras sequencial e indexada nomeiam o divisor em nanossegundos
  por segundo com o tipo `double` já usado nas conversões.
- A rotação nomeia os offsets de versão e variante no identificador
  da sessão. As máscaras hexadecimais continuam explícitas nos dois
  bytes, preservando os bits aleatórios fora desses campos.
  [Formato LSREC](recording-format.md)
- Passaram 95 testes Qt e 95 headless, incluindo a busca por timestamp
  com regressão ao cruzar a fronteira de 32 bits. A comparação antes
  e depois produziu 870 bytes idênticos de metadados para 18 janelas
  e verificou versão, variante e identidade compartilhada nos dois
  segmentos de cada execução. Os UUIDs das duas execuções foram
  gerados independentemente. Evidências em `ctest-index-uuid-*.log`
  e `index-uuid-comparison.log`.
- A coleta integral das 135 unidades registrou nove diagnósticos
  únicos a menos. Evidência em `after-index-uuid.log`.

## Argumentos da CLI de exportação

- Os dois modos DRC nomeiam as posições de entrada, opção de saída
  e destino. A verificação exige cinco argumentos, contando o
  executável. A seleção de canais LSREC reutiliza
  `CAPTURE_CHANNEL_SLOTS`, com a comparação em `unsigned` e a
  numeração externa de 1 a 8. O cache mantém a conversão em `size_t`
  e a barra de progresso mantém 40 colunas.
  [Relatórios e exportação](reporting-and-export.md)
- A comparação entre os dois executáveis verificou códigos de
  saída, mensagens, progresso e 13 arquivos exportados em 36 casos.
  Incluiu ambas as opções de destino DRC, os limites de canal e o
  maior valor de MiB representável pelo cache e seu sucessor.
  Passaram 23 testes Qt e 23 headless, incluindo o teste da instalação.
  Os dois diagnósticos da unidade foram eliminados. Evidências em
  `export-cli-contract-comparison.log`, `ctest-export-cli-*.log` e
  `after-export-cli-targeted.log`.

## Conversão Scope CSV e cabeçalhos TSV legados

- A conversão nominal do Scope.exe e a verificação de
  representabilidade usam os mesmos coeficientes `double`, na mesma
  ordem de operações. O retorno da conversão continua arredondado
  para `float` e a verificação inversa continua a truncar. Os
  coeficientes são da fórmula de exportação observada. A validação
  elétrica da conversão nominal permanece em aberto.
  [Conversão nominal](../reverse-engineering/legacy-formats.md)
- O exportador TSV nomeia o intervalo padrão de 1 µs e as nove
  casas decimais usadas ao escrever `#CLOCK`. A precisão das amostras
  e o preenchimento de canais curtos continuam explícitos.
- A comparação byte a byte confirmou 8.257.536 conversões, cobrindo
  cada código de `int16_t` em todas as 14 posições de ponta e as nove
  escalas, além de 8.259.426 verificações de representabilidade.
  Também coincidiram os 463 bytes das saídas de texto.
- Passaram 33 testes Qt e 33 headless. A primeira execução headless,
  em paralelo, perdeu a janela de interrupção do teste de recuperação
  `StagingKillAndSafeRetry`. A repetição em série passou toda a seleção.
  A análise direcionada registrou quatro diagnósticos únicos a menos.
  Evidências em `after-legacy-text-targeted.log`,
  `legacy-text-byte-comparison.log` e `ctest-legacy-text-*.log`.

## Busca de recuperação e buffers dos contêineres C, D e E

- A busca de sincronização dos contêineres D e E usa o mesmo buffer
  de 64 KiB. A busca sequencial de frames do contêiner C nomeia os
  seis bytes mínimos de entrada para tentar descobrir o comprimento
  de um frame. O contêiner D nomeia a folga de 4.096 bytes na reserva
  do buffer de escrita. O contêiner E nomeia o limiar de 64 bytes
  para tentar comprimir o diretório e lê a assinatura pelo seu tamanho.
- A leitura e reconstrução dos lotes reutilizam o limite de canais
  LSREC. A conversão de timestamps mantém o divisor `double`
  compartilhado pelo decodificador comum e pelo leitor E. As
  máscaras e deslocamentos das duas rotinas little-endian continuam
  explícitos e são os dez diagnósticos restantes da unidade.
  [Compressão avançada](../benchmarks/lsrec-compression-advanced.md)
- A análise direcionada passou de 21 para 10 diagnósticos na unidade.
  Passaram 43 testes Qt e 43 headless de compressão e integridade.
  A comparação antes e depois confirmou 1.375.747 bytes idênticos,
  incluindo os contêineres gerados, a descompressão de C sem tabela
  de busca e o replay de D e E após inserir 70.000 bytes entre chunks.
  Evidências em `after-compression-recovery-limits-targeted.log`,
  `ctest-compression-recovery-limits-*.log` e
  `compression-recovery-limits-comparison.log`.

## Padrões de chunk, seleção e cache no Arch E v2

- `ArchEV2Options` nomeia os padrões de 64 KiB para o alvo do
  chunk, 8 MiB para o limite e 256 KiB para o buffer de `stdio`.
  O layout do cabeçalho nomeia sete bytes reservados e mantém a
  asserção independente de 96 bytes.
- `ALL_ACTIVE_CHANNELS_MASK` identifica o seletor `0xFF` nas
  leituras padrão, na auditoria e na reconstrução. A estimativa
  de cache documenta no nome que a capacidade inline de 15 caracteres
  do ID é uma hipótese do cálculo, dependente da implementação de string.
  Os offsets de versão e variante do UUID ganham nomes e as máscaras
  permanecem explícitas.
  [Compressão avançada](../benchmarks/lsrec-compression-advanced.md)
- A comparação antes e depois confirmou 91.306.840 bytes idênticos
  no contêiner, no LSREC reconstruído e nos resultados das leituras com
  a opção padrão e todas as 256 máscaras explícitas. Passaram 43
  testes Qt e 43 headless. A análise direcionada reduziu 17
  diagnósticos únicos. Evidências em `arch-e-v2-defaults-comparison.log`,
  `ctest-arch-e-v2-defaults-*.log` e `after-arch-e-v2-defaults-targeted.log`.

## Larguras de campos Zstd e limite dos filtros Pack12

- A inspeção Zstd nomeia as larguras da assinatura, do campo de
  comprimento em frames ignoráveis, do cabeçalho de bloco e do
  checksum opcional. A tabela do tamanho de conteúdo mantém a
  exceção de um byte para flag zero com segmento único. O treino de
  dicionário mantém o limite local de 256 bytes e a saída fica intacta
  quando a entrada é rejeitada por esse limite.
- Os filtros Pack12 e Delta1Mod12Pack12 reutilizam o limite ADC de
  4.095 com a comparação em `unsigned`. Os nibbles, máscaras e
  deslocamentos permanecem explícitos nas operações de codificação.
  A inclusão do contrato ADC acrescentou 17 emissões duplicadas de
  headers já inventariados. O recorte eliminou três diagnósticos únicos.
  [Compressão LSREC](../benchmarks/lsrec-compression.md)
- Passaram 43 testes Qt e 43 headless. A comparação confirmou
  203.473 bytes idênticos em 16 combinações de cabeçalho e seus
  prefixos, cinco capacidades de dicionário e 131.072 entradas dos
  dois filtros, cobrindo toda a faixa de `uint16_t` em cada um.
  Evidências em `codec-wire-limits-comparison.log`,
  `ctest-codec-wire-limits-*.log` e `after-codec-wire-limits-targeted.log`.

## Parâmetros dos sinais no corpus de compressão

- O corpus nomeia a taxa de referência de 200 kHz usada para
  construir as formas de onda. A taxa gravada nos metadados continua
  a vir da configuração. A mistura usa oito tipos de sinal e nomeia
  os parâmetros de nível, amplitude, ruído e decaimento dentro dos
  cenários a que pertencem.
- A transformação nominal do ADC sintético compartilha o zero e a
  escala nos dois sentidos. A saturação reutiliza
  `core::MAX_RAW_ADC_CODE` com conversão explícita para `float`.
  Os multiplicadores comuns da semente continuam `unsigned long long`,
  e os deslocamentos e multiplicadores do SplitMix64 permanecem na
  própria fórmula. A gaussiana aproximada continua a consumir seis
  amostras uniformes por chamada. As duas trilhas de ruído bruto
  mantêm suas sequências próprias.
- Os valores padrão do corpus identificam a máscara inicial,
  a taxa nos metadados, a contagem de blocos e a semente.
  [Corpus sintético](../benchmarks/lsrec-compression.md#32-corpus-sintético-determinístico)
- Os 14 diagnósticos restantes do arquivo de implementação abrangem
  os coeficientes e deslocamentos do SplitMix64, os índices de seleção
  na mistura, a transformação linear de `[0, 1)` para `[-1, 1)`,
  a máscara de 12 bits, os misturadores próprios da semente de
  `RandomNoise` bruto e as frações dos percentis p95 e p99.
- Passaram 43 testes Qt e 43 headless. A análise direcionada reduziu
  43 diagnósticos únicos. A comparação cobriu 73 gravações, com 72
  combinações dos 12 sinais, dois formatos e três cadências usando
  todos os oito canais, mais uma gravação com a configuração padrão.
  Coincidiram 11.268.932 bytes após normalizar os horários de parede.
  Os 292 CRCs originais dos cabeçalhos e trailers foram verificados
  antes dessa normalização. Evidências em `corpus-signals-comparison.log`,
  `ctest-corpus-signals-*.log` e `after-corpus-signals-targeted.log`.

## Larguras do diretório colunar e recuperação

- Os leitores e escritores do diretório compartilham as larguras
  de campo de 2, 4 e 8 bytes. As operações little-endian, o bit de
  sinal do ZigZag e a máscara de proteção do último octeto ULEB128
  continuam visíveis. Uma comparação de 60 combinações de layout,
  política de CRC e geometria confirmou 10.602 bytes idênticos,
  incluindo diretórios codificados e decisões para entradas truncadas.
- Arch D reutiliza a largura do UUID LSREC. O rodapé Arch E usa
  o tamanho da assinatura e as opções nomeiam o alvo de 64 KiB de
  seu próprio contêiner. As asserções de layout guardam os tamanhos
  esperados independentes. O relatório de recuperação nomeia o
  divisor de nanossegundos e mantém a subtração inteira antes da
  conversão para `double`.
- A análise direcionada reduziu dez diagnósticos únicos. Passaram
  45 testes Qt e 45 headless de compressão, integridade e recuperação.
  Evidências em `after-columnar-widths-targeted.log`,
  `ctest-columnar-widths-*.log` e `columnar-widths-comparison.log`.
- Dos 88 avisos restantes no componente de compressão e recuperação,
  63 estão nas operações de bits de `arch_e_v2.cpp`, `codecs.cpp`,
  `columnar_meta.cpp`, `experimental_containers.cpp` e
  `reversible_filters.cpp`. Outros 11 estão nas asserções de tamanhos
  esperados e 14 correspondem aos parâmetros e índices explícitos do
  corpus documentados acima. Essas ocorrências foram mantidas.

## Limiares dos detectores automotivos

- CKP e CKP/CMP compartilham o mínimo de 200 amostras do detector.
  A análise nomeia os limites de classificação Hall, a excursão
  mínima, a tolerância e a contagem de extremos repetidos para indicar
  clipping. O cálculo de fase conserva os 720° do ciclo e a referência
  fixa de 60 posições por volta para o resultado em unidades de dente,
  inclusive em uma roda 36-1. A média dos extremos do CMP mantém
  `0.5F` explícito. O guia registra os limiares de relação entre
  períodos já aplicados pelo código (1,75 e 2,5).
  [Análise automotiva](automotive-analysis-pipeline.md)
- O detector de ignição secundária legado nomeia a janela de busca,
  a tensão mínima e a escala de oito divisões. Reutiliza o teto
  ADC no cálculo em `double` e no limite dos resultados em contagens.
  A análise nomeia também os divisores de tempo e a hipótese de
  duas voltas por intervalo de centelha ao estimar RPM.
- A comparação antes e depois confirmou 28.826 bytes idênticos
  em 183 diagnósticos, incluindo as rodas 60-2 e 36-1, os limites de
  entrada, as duas polaridades e a conversão ADC legada. O clang-tidy
  registrou 27 diagnósticos únicos a menos.
- Passaram 11 testes headless. Com os AMR do fabricante habilitados,
  27 testes Qt passaram, incluindo o de ignição real. O teste
  `InjectorRealAmr` reproduziu a falha já documentada em
  `diag_real.valid`. A execução independente com as fontes do Git e
  as atuais retornou o mesmo relatório inválido e 152,66 ms.
  Evidências em `automotive-detectors-comparison.log`,
  `automotive-vendor-injector-comparison.log`,
  `ctest-automotive-detectors-*.log` e
  `after-automotive-detectors-targeted.log`.
  [Execução anterior com os AMR do fabricante](clang-tidy-windows.md)

## Categorias e canais dos diagnósticos automotivos

- A apresentação usa a mesma lista ordenada para exibir os rótulos
  e filtrar os presets. O índice inicial continua a selecionar todas
  as categorias e os índices fora da lista retornam vazio. A ordem
  da lista é o contrato da interface e é independente dos valores
  numéricos de `DiagnosticCategory`.
- A validação de canais usa as posições do lote de amostras e mantém
  os índices assinados de 0 a 7. O canal de corrente opcional do
  injetor continua a ser enviado como `-1` quando está ausente ou
  fora da faixa. O preset limita o percurso aos bits do campo da
  máscara e mantém o fallback para CH1 quando nenhum bit é marcado.
- A busca do catálogo conserva a normalização da faixa de ASCII e
  das sequências UTF-8 que começam em `0xC3` e constam da tabela local.
  A capacidade inicial de 50 procedimentos permanece uma reserva
  para o vetor do catálogo.
  [Catálogo automotivo](automotive-catalog-guide.md)
- A comparação byte a byte confirmou 103.230 bytes idênticos em
  12 índices de categoria, nove consultas ao catálogo, 312 chamadas
  de diagnóstico com verificação dos argumentos de leitura e 1.024
  máscaras de presets. Evidência em
  `automotive-presentation-comparison.log`.
- Passaram 36 testes Qt, incluindo o smoke test do Qt Quick com
  renderização por software, e cinco headless. A execução padrão
  pulou os dois testes opcionais com AMR do fabricante, cuja execução
  separada está registrada na seção anterior. A coleta integral
  reduziu 11 diagnósticos únicos. Evidências em
  `after-automotive-presentation.log`, `ctest-automotive-presentation-qt-full.log` e
  `ctest-automotive-presentation-headless.log`.

## Limites de entrada e unidades de DSP na apresentação

- `FftProcessor::MIN_INPUT_SAMPLES` reúne o mínimo de 16 amostras
  usado pelo processador, pelo agendamento da FFT, pela consulta de
  status e pela fonte de dados do controlador. O piso do tamanho
  solicitado da transformada e o mínimo configurável permanecem
  separados. A mensagem traduzível continua com o mesmo texto.
- O espectro e a análise XY validam o canal pelo número de posições
  de `SampleBatch`. Os limites das janelas e escalas do espectro
  acompanham os enums que já definem os valores recebidos da interface.
- A FFT compartilha o fator de 20 dB nas fórmulas de amplitude
  de pico e RMS e nomeia a magnitude inicial da busca pelo pico.
  Os coeficientes das janelas e a fórmula de Nyquist permanecem
  explícitos. Os cursores nomeiam os fatores de conversão e os
  limites das unidades usadas na formatação. O canal matemático
  conserva os fatores de prefixo SI em `float`.
- A comparação com `HEAD` confirmou 464.983 bytes idênticos em
  288 casos de FFT, incluindo o limite de 16 amostras, bin nulo e
  magnitudes quase nulas, além de 23 formatos de cursor e 12 casos
  de conversão das unidades do canal matemático. Evidência em
  `dsp-shared-limits-comparison.log`.
- As comparações de 12 configurações no espectro e 12 em XY
  produziram 1.640 bytes idênticos de chamadas à fonte, estados
  e mensagens, incluindo tentativas de selecionar canais e opções
  fora da faixa. Evidência em `dsp-shared-limits-ui-comparison.log`.
- Passaram 72 testes Qt e 22 headless, incluindo o smoke test do
  Qt Quick, o estado de FFT indisponível e a reconfiguração da janela.
  A coleta integral reduziu 21 diagnósticos únicos. As inclusões
  diretas do contrato do lote acrescentaram 19 emissões duplicadas
  de cabeçalhos já inventariados. Evidências em
  `ctest-dsp-shared-limits-*.log` e `after-dsp-shared-limits.log`.

## Padrões de cursores, cor da referência e escala Vpp

- O segundo cursor começa em 1 ms no motor de apresentação e em
  sessões novas ou sem campo persistido. As duas inicializações
  agora usam o mesmo padrão. Uma posição gravada, inclusive zero,
  continua a prevalecer na leitura da sessão.
- A cor inicial da referência nomeia o branco opaco no próprio
  formato RGBA. `calculate_calibrated_vpp()` usa o limite ADC de
  12 bits como divisor padrão `int16_t` e nomeia a extensão de
  oito divisões do cálculo legado. O divisor explicitamente passado
  pelo chamador mantém precedência, inclusive no caso inválido.
  [Evidência de medição](../reverse-engineering/behavior-corpus.md)
- A comparação antes e depois registrou 15.607 bytes idênticos,
  incluindo 1.029 cálculos Vpp, quatro variações de sessão e os
  valores padrão de cursor e referência. Evidência em
  `dsp-scale-defaults-comparison.log`.
- Passaram 57 testes Qt e 23 headless, incluindo persistência,
  replay de referências e o smoke test do Qt Quick. Evidências em
  `ctest-dsp-scale-defaults-*.log`. A coleta integral reduziu cinco
  diagnósticos únicos, conforme `after-dsp-scale-defaults.log`.
- Os 21 diagnósticos restantes no código de DSP e análise automotiva
  são 19 coeficientes, harmônicos e fatores de inclinação das janelas
  da FFT, o fator de Nyquist e a média dos extremos usada para calcular
  o limiar do CMP. Os valores permanecem nas fórmulas para que possam
  ser comparados com suas definições.

## Limites de canais e pré-disparo na aquisição

- `TriggerConfig::MAX_PRE_TRIGGER_PERCENT` centraliza o limite de 100%
  usado pelo CLI, pelo backend USB e pelo contrato RPC. A configuração
  de 50% exigida pelo modo Triggered na taxa 0 segue como regra específica.
- `SampleBatch::CHANNEL_SLOTS` é a referência para os oito canais no
  histórico e em `AcquisitionOptions`. A sessão verifica, em compilação,
  a correspondência com a dimensão dos vetores de faixas e sondas da API.
- `REFERENCE_TONE_PEAK_V` dá nome à amplitude de pico de 2,5 V da
  referência opcional do simulador. `BYTES_PER_MIB` e `MIB_SHIFT`
  explicitam as conversões usadas no resumo da gravação e no indicador
  da fila, preservando o texto da CLI e a política do limite em bytes.
- Dos 17 diagnósticos restantes, 15 são entradas explícitas das tabelas
  de taxa de amostragem e faixa vertical. Os dois fatores `3.0` integram
  o quadrado de um segmento linear no cálculo RMS.

A nova coleta analisou 135 unidades sem erros. A comparação antes e
depois produziu os mesmos códigos de saída e o mesmo texto em 81 casos
de CLI, dos quais 13 aceitos e 68 rejeitados. A leitura contínua retornou
os mesmos resultados em 56 casos de borda, cobrindo os canais extremos,
a tolerância de um quarto de amostra e lotes com lacuna.
Os builds Windows passaram e o CTest selecionado passou em 59 casos com
Qt e 58 em headless. Quatro gravações simuladas também produziram CSVs
idênticos antes e depois, com a referência em CH1 ou somente CH8 ativo
e com limites da fila de 1.048.575 e 1.048.576 bytes. O resumo da fila
mostrou os mesmos 0 e 1 MiB nas respectivas fronteiras.

## Literais dos pacotes USB

Os 52 diagnósticos de `packets.hpp` permanecem nos pontos em que o
valor pode ser conferido diretamente com o layout, a tabela ou a
fórmula correspondente.

| Ocorrências | Contrato |
| --- | --- |
| 11 | Taxas medidas de palavras por segundo e divisores do relógio Triggered, mantidos nas tabelas de cada modo. |
| 15 | Profundidades de referência em palavras e fatores de tempo do comando AC, conforme a base selecionada. |
| 21 | Deslocamentos em bits e máscaras de byte. A ordem de cada campo continua visível no empacotamento. |
| 3 | Coeficientes da fórmula do sensor de temperatura em volts, volts por grau Celsius e graus Celsius. |
| 1 | Largura física de seis vias no descarte de varreduras finais em duas bases Triggered. A condição preserva a tabela de larguras observadas. |
| 1 | Segundo byte `0x5A` do poll A5, confirmado nas capturas. A função do byte dentro do firmware segue desconhecida. |

[Protocolo e capturas USB](../reverse-engineering/usb-protocol.md)

## Layout e critérios de leitura da calibração USB

- A tabela de zero usa `ANALOG_INPUT_CHANNELS`, a mesma geometria de
  oito entradas das mensagens A2 e AA. Quatro grupos de offset
  antecedem os divisores de escala a partir da palavra 32. A tabela de
  amplitude tem quatro grupos próprios e começa o conjunto de palavras
  altas também na palavra 32. Os dois deslocamentos derivam do layout
  da respectiva tabela. [Tabelas de calibração](../reverse-engineering/usb-protocol.md)
- Os intervalos de offset do ADC são inclusivos. A leitura de zero
  aceita 1.500–2.600 e devolve 2.048 fora desse intervalo. O predicado de
  validade aceita 1.700–2.400. A faixa de ±20 V tem um filtro de ganho
  próprio, de 0,8 a 1,25 em `float`. Esses limites descrevem critérios
  do LibreScope. Sua origem experimental segue sem confirmação.
- Os numeradores `float` do ganho de zero foram nomeados por faixa. Os
  numeradores da rotina de amplitude continuam junto à fórmula e à
  condição de grupo. Os dados nominais da tabela permanecem em grupos
  explícitos de oito palavras. Os dois deslocamentos de 8 bits dos
  decodificadores continuam ao lado das operações little-endian.
- A análise direcionada em quatro unidades registrou dois diagnósticos
  em `calibration.hpp`, correspondentes a esses deslocamentos. As
  mesmas quatro unidades produziram 810 diagnósticos únicos tanto com
  `readability-magic-numbers` isolado quanto com os dois nomes do check
  habilitados. A comparação antes e depois percorreu os 65.536 códigos de entrada da
  tabela, alternou os canais, exercitou os grupos e canais inválidos e
  produziu 7.143.751 bytes idênticos de resultados. A suíte selecionada
  passou em 66 casos com Qt e 55 em headless, incluindo replay e perfis
  de calibração.

## Padrões do editor e temporização do gerador

- O modelo e o codificador B9 usam a mesma validação para três, cinco
  ou oito trilhas. `DigitalPattern::TRACK_SLOTS` registra os oito bits
  disponíveis na posição USB e o backend usa todos eles para ativar
  ou parar a saída. `GENERATOR_TIME_COMMAND_BYTES` identifica os seis
  bytes de B9. Os deslocamentos little-endian e os coeficientes de
  contagem continuam visíveis junto aos campos. O efeito elétrico do
  argumento B9 continua pendente de medição.
  [Formato e capturas do gerador](../reverse-engineering/generator.md)
- O modelo reutiliza o limite de 1.440 posições do editor no protocolo
  e o comprimento do vetor de níveis iniciais de `SquPattern`. As
  máscaras `0xFF` continuam explícitas nos pontos que selecionam o byte
  de saída de cada palavra SQU.
- A onda quadrada começa em 1 kHz, 40 posições e 50% de ciclo ativo.
  O gerador do preset limita o ciclo ativo a 5–95%. Os presets CKP
  compartilham 1.000 RPM, 720 posições e uma fase inicial de CMP de 90°.
  O pulso de um dente ocupa metade do próprio dente, conforme o
  `CKP_TOOTH_HIGH_DUTY_CYCLE`. As sequências de passo inteiro e onda
  usam a taxa padrão de 200 Hz, enquanto a de meio passo no editor
  usa 400 Hz. Todas as três usam dez ciclos por padrão.
- A comparação antes e depois produziu 657.950 bytes idênticos. Cobriu
  os nomes e aliases dos presets, os limites de ciclo ativo, rodas de
  360° e 720°, as 65.536 entradas da validação de trilhas do modelo
  e os 256 valores de trilhas de B9 nos limites de tempo. A comparação
  também cobriu os dados SQU, a divisão em pacotes e o cálculo de
  frequência. O CTest direcionado passou em 73 casos com Qt e 46 em
  headless. A análise direcionada em cinco unidades registrou sete
  ocorrências no modelo e no protocolo do gerador. Todas correspondem
  a máscaras de posição e deslocamentos de campos serializados.

Completam este grupo as ocorrências intencionais dos pacotes e da
calibração descritas acima, os nove literais no backend e no
diagnóstico USB, e os três fatores das equações triangulares e de
dente de serra do simulador. Entre as ocorrências USB estão a largura
de seis vias da inspeção ADC, as representações de campos em bits,
as fronteiras ASCII, a contagem `0x0BB0` observada no início do Scan
e o período inicial substituído ao confirmar a configuração.

## Valores padrão LSREC e limites do cliente RPC

- `CaptureChannelTransform` nomeia a escala inicial de 0,010 V por
  contagem e o zero inicial de 2.048 contagens. Esses valores são
  `float` e fazem parte dos bytes da extensão v4, inclusive nas
  posições que o gravador deixa com os valores iniciais. A seleção
  padrão do leitor indexado e do exportador usa
  `ALL_CAPTURE_CHANNELS_MASK`, derivada dos oito canais do formato.
  [Formato da gravação](recording-format.md)
- `LSREC_BITS_PER_BYTE` também define o passo de deslocamento dos
  campos little-endian de índice e CRC na extensão v5. Os 32 literais
  remanescentes no grupo LSREC cobrem oito checagens independentes de
  layout, 16 índices, máscaras e deslocamentos do CRC IEEE, quatro
  posições e máscaras da representação textual do UUID e quatro
  máscaras binárias de versão e variante na criação do UUID.
  [Formato da extensão](capture-rotation-and-manifest.md)
- A configuração RPC inicial declara a máscara `0x0f` para CH1–CH4.
  A espera inicial de resposta síncrona e assíncrona é de 5.000 ms.
  A cadência de verificação das requisições assíncronas é de 250 ms.
  O cliente lê até 64 KiB por operação de socket. A alteração do prazo
  assíncrono via `set_timeout` e a espera explícita de `call_sync`
  continuam independentes. Os dois literais remanescentes no grupo
  expressam a largura de oito bytes aceita no wire e a máscara do
  nibble baixo usada ao exibir um byte em hexadecimal.
  [Serviço local](local-service.md)
- A comparação produziu 810 bytes idênticos, cobrindo a extensão de
  transformação padrão, identidades de segmento com índices nas
  fronteiras de byte e a requisição RPC de configuração padrão.
  As duas versões rejeitaram a corrupção de cada byte nas nove
  extensões de segmento exercitadas. Um servidor local sem resposta
  verificou o encerramento da conexão, a limpeza das requisições
  pendentes e os prazos padrão e explícito nas duas rotas do cliente.
- A análise direcionada em sete unidades registrou 144 diagnósticos
  únicos com os dois aliases habilitados. Os 130 testes selecionados
  com Qt passaram. Em headless, 127 de 128 passaram na primeira
  execução. `V5IntegrityAcrossByteBoundaries` atingiu o limite de
  30 segundos já observado na rodada anterior. O teste passou em
  12,19 segundos quando executado isoladamente no mesmo build.

## Centro da grade e traços do visor

- `WAVEFORM_CENTER_FRACTION` registra o centro normalizado usado no
  zoom, no pan e no alinhamento dos traços com a grade. O Qt Quick
  mantém `float` para os vértices das linhas centrais e `double` para
  as operações de viewport e do modo XY. O Widgets continua usando
  `double` no posicionamento vertical de traços e marcadores. Ambos
  reaproveitam os oito canais de `SampleBatch`.
- As frações dos segmentos tracejados da grade e da linha de disparo
  são parâmetros distintos. O disparo mantém 20 segmentos e o
  gerador mantém larguras de 1,5 px para as trilhas e para os cursores.
  A cor padrão da grade Quick é reutilizada ao aplicar a opacidade
  do tema. No Widgets, a mesma cor do disparo é usada na linha e no
  marcador. Os 40 avisos remanescentes nesses renderizadores são
  componentes RGB e de opacidade das paletas locais.
- Os 16 testes Qt selecionados passaram, incluindo Quick, Widgets e
  o gerador. A análise direcionada usou os dois aliases em quatro
  unidades. A comparação de geometria, materiais e viewport Qt Quick
  produziu 918.012 bytes idênticos em quatro estilos de grade, três
  temas, três intensidades, dois níveis de disparo e três presets do
  gerador. Três capturas do Widgets produziram 2.959.604 bytes de
  pixels idênticos. A geometria Quick foi comparada com um sinal REF
  fixo, sem depender dos lotes emitidos pelo simulador em tempo real.
  [Árvore de renderização](qt-quick-migration.md)

## Geometria e valores iniciais do controlador

- `ANALOG_CHANNEL_COUNT` deriva dos slots de `SampleBatch`. A validação
  de índices, o limite da máscara USB, as paletas, os vetores de
  serviço, os loops de replay e a exportação passam a usar essa
  geometria ou o tamanho do próprio contêiner. A interface continua
  apresentando CH1–CH8, com índices internos de 0 a 7.
- `DEFAULT_HISTORY_BUDGET_BYTES` vincula os 32 MiB anunciados pela
  interface ao orçamento inicial do histórico local. Os 512 pontos
  iniciais da janela de análise são atualizados quando chegam os
  dados da aquisição. A configuração de sessão usa o padrão de
  pré-disparo do contrato de trigger. A escala das sondas, os dígitos
  significativos dos rótulos de taxa e a faixa informativa da sonda
  personalizada conservam seus tipos e valores.
- Os valores padrão da exportação de imagem são 1.280 × 720 px.
  Os relatórios têm um identificador próprio para REF e mantêm
  1 ms/div como fallback de metadados. A tabela de bases permanece
  expressa diretamente em segundos por divisão.
- A comparação antes e depois produziu 70.806 bytes idênticos dos
  valores iniciais, configurações de canais, opções de taxa e
  resultados de 12.384 combinações de modo, taxa e máscara USB. A imagem
  exportada pela chamada Qt com os argumentos padrão produziu
  3.686.400 bytes de pixels idênticos.
- Os 51 testes Qt selecionados passaram, incluindo interface, replay,
  histórico, serviço, presets, sessões e relatórios. A análise
  direcionada em seis unidades deixou dois diagnósticos nos arquivos
  revisados do controlador, ambos em componentes RGB da cor inicial
  de canal.

## Tabela e cadência da janela Widgets

- A tabela usa identificadores comuns para os sete cabeçalhos e
  para a escrita de medições. A contagem de canais do lote também
  determina as linhas, os controles e a posição da linha de expansão
  no painel de canais. As cinco escalas de tensão e as seis opções
  de categorias automotivas guardam o rótulo ao lado do valor ou
  filtro aplicado.
- A janela começa em 1.200 × 750 px e reserva 180 px para a tabela.
  O temporizador de repintura mantém 33 ms e o modo Single do
  Widgets mantém a janela de 150 ms. A rotina legada de ignição
  mantém 100 contagens sintetizadas por volt e calibração de
  10 V/div. A base de 100 kSa/s é o fallback aplicado quando o
  lote informa uma taxa inválida. A origem experimental desse
  fallback permanece sem confirmação.
- A comparação antes e depois produziu 2.785 bytes idênticos de
  dimensões, cabeçalhos, listas de presets e medições de um replay
  AMR controlado de oito canais. Sete capturas do visor cobriram as
  cinco escalas e dois índices inválidos, com 6.959.732 bytes de
  pixels idênticos. A comparação também verificou a parada do modo
  Single nas duas versões.
- Passaram 21 testes Qt da seleção de Widgets, presets e ignição.
  `IgnitionSecondaryRealAmr` foi pulado por falta de
  `LIBRESCOPE_VENDOR_WFM_DIR`. A análise direcionada em duas unidades
  deixou zero diagnósticos nos arquivos da janela principal.

## Medições REF, quadros de replay e opções de gravação

- A formatação de REF nomeia os limites de unidade e os fatores de
  conversão em `float`. A leitura mantém as abreviaturas `s`, `ms`,
  `µs`, `ns`, `Hz`, `kHz` e `MHz`, com as casas decimais específicas
  de cada unidade e os mesmos indicadores de medição indisponível.
- `BYTES_PER_MIB` é o fator inteiro usado tanto na rotação por
  tamanho quanto na reserva de disco. Zero continua desabilitando a
  rotação por tamanho e permitindo uma reserva explícita zero.
  Uma reserva negativa continua delegando a escolha ao serviço.
  [Opções de gravação](local-service.md)
- Os quadros de replay e o contrato de exibição usam o mesmo vetor
  de estatísticas, dimensionado pelos slots de `SampleBatch`. A
  conversão cobre os oito canais e é feita quando o canal contém
  amostras ADC e ainda não tem amostras em unidades físicas. O
  progresso DRC e LSREC usa o mesmo limite nominal de 100% e conserva
  a aritmética de cada rota.
- A comparação antes e depois produziu 40.876 bytes idênticos.
  Cobriu 144 configurações de medições REF nos limites de unidade e
  validade, 450 combinações de opções de gravação e três quadros de
  oito canais com dados ADC, dados físicos e canais vazios.
- Passaram os 71 testes Qt selecionados, incluindo replay após
  lacunas, exportação, histórico, serviço local e referências.
  A análise em cinco unidades com ambos os aliases deixou zero
  diagnósticos nos arquivos desta etapa.

## Cursores do gerador, Qt Quick e latência dos benchmarks

- Os cursores do gerador começam em 20% e 80% do padrão. A leitura
  usa o eixo de 720°, com conversões distintas de tempo e frequência.
  As fontes Windows Segoe UI e Arial usam o mesmo tamanho padrão de
  nove pontos no Qt Quick. Permanecem 42 componentes de cor e opacidade
  nos renderizadores e no controlador. A base 16 fica explícita na
  chamada que exibe um opcode USB em hexadecimal.
- A comparação do gerador produziu 41.306 bytes idênticos de leitura
  em seis presets e 216 pares de posições. Incluiu posições acima
  e abaixo dos limites dos cursores. A ajuda de linha de comando do
  Qt Quick também foi idêntica antes e depois. Passaram os 23 testes
  selecionados com Qt, incluindo os de replay e serviço do gerador,
  e os 40 casos selecionados em headless.
- Os benchmarks de gravação e IPC nomeiam as frações p50, p95 e p99.
  O primeiro seleciona `ceil(p × n) − 1` após ordenar as amostras.
  O segundo seleciona o inteiro mais próximo de `p × (n − 1)`.
  O benchmark de gravação também identifica a posição do argumento
  `--sync-on-close`. O IPC usa a dimensão de canais do contrato RPC.
- Quatorze invocações rejeitadas produziram o mesmo código de saída
  e as mesmas mensagens antes e depois. Os seis arquivos LSREC
  gerados com Triggered, Roll e Scan passaram na auditoria de CRC,
  sequência e quantidade efetiva de blocos. Os ensaios IPC por
  consulta e por assinatura produziram quadros e percentis coerentes
  nas duas versões. As contagens variaram entre algumas execuções
  cronometradas.

## Cargas dos benchmarks de pipeline e renderização

- O pipeline nomeia os transientes dos sinais sintéticos por altura,
  período e largura, a taxa de 200 kSa/s para as etapas de DSP e o
  deskew de 50 µs no gráfico XY. A gravação e o histórico fornecem
  suas próprias taxas ao gerador de amostras. O sinal para a FFT
  usa o maior tamanho da lista de cargas, e o resumo seleciona o
  primeiro e o último resultados do mesmo conjunto de FFT.
- Os perfis Float32 e Raw16 produziram os mesmos contadores de
  operações, bytes e amostras em 26 cargas por perfil. A comparação
  exclui dessas contagens a observação cronometrada do simulador.
  Os quatro arquivos LSREC passaram na verificação de integridade
  com 1.000 blocos cada. Comparados antes e depois, foram idênticos
  todos os bytes fora dos timestamps de abertura e fechamento e
  dos CRCs que cobrem esses timestamps.
- O benchmark de renderização nomeia as divisões e a escala de
  tensão do visor simulado. O caminho Min/Max usa dois vértices
  por coluna de pixels, e ambos os caminhos contabilizam duas
  coordenadas por vértice. Os fatores e as frações de percentis
  mantêm os tipos originais. As nove combinações de amostras e
  canais produziram as mesmas contagens de vértices.
- Permanecem 24 diagnósticos no pipeline e 27 na renderização.
  Eles abrangem a formatação das colunas do relatório, as entradas
  da matriz de cargas, a ordenação dos resultados resumidos, os
  valores de preenchimento da fixture do pool e os coeficientes
  elementares da mediana e da senoide. Os três testes de benchmark
  com Qt e os dois em headless passaram.

## Valores iniciais e migração de sessões, RFC e SQU

- Os vetores de canais e medições da sessão e a validação de fontes
  analógicas derivam dos slots de `SampleBatch`. O código de fonte 9
  continua reservado à referência no documento. Os valores de
  pré-disparo usam o padrão e o limite do contrato de trigger.
- A sessão nomeia a geometria inicial da janela e os valores do
  gerador restaurado. As posições digitais ocupam um byte por máscara.
  Os níveis iniciais conservam o vetor de palavras de 16 bits do
  formato SQU. A validação mantém os limites inclusivos e a exigência
  de números inteiros, com a seleção de 3, 5 ou 8 trilhas explícita.
- Uma estrutura RFC recém-criada preserva 4.000 amostras e o zero
  nominal de 2.048 contagens ADC. O padrão SQU continua iniciando com
  40 posições de 50 µs e oito trilhas. As operações little-endian
  permanecem visíveis nos codificadores e decodificadores.
- A comparação antes e depois produziu 5.218.484 bytes idênticos.
  Incluiu o documento padrão, 280 entradas de migração e validação,
  o JSON compacto e formatado, os avisos e as seções restauradas,
  além de arquivos RFC e SQU nas fronteiras de contagem de amostras
  ou posições.
- Os 49 testes selecionados com Qt e os 23 em headless passaram.
  A análise direcionada em cinco unidades deixou, nos arquivos
  revisados, dois diagnósticos na lista de contagens de trilhas,
  quatro nos deslocamentos do RFC e seis nas operações de bits do SQU.

## Valores padrão dos relatórios e limites dos utilitários

- O gráfico padrão do relatório usa 1.200 × 600 px. Os dados
  iniciais mantêm 100 kSa/s e 1 ms/div, e a grade de canais deriva
  dos slots de `SampleBatch`. O controlador usa esse mesmo valor
  inicial de tempo por divisão quando falta uma base selecionável.
  A imagem raster, o CSV e o mapa de opções coincidiram antes e
  depois, incluindo a exportação de oito canais.
- A publicação de arquivos tenta até oito nomes de diretório
  temporário. A CLI diferencia a forma de recuperação da forma
  de verificação com contagem esperada de blocos. O diagnóstico
  de lacunas converte os timestamps de nanossegundos para segundos
  com o mesmo fator em `double`. A comparação confirmou onze
  chamadas rejeitadas, duas verificações de uma sessão íntegra
  e a recuperação de uma sessão com uma lacuna de sequência.
- A validação do driver calcula o trecho numérico pelo comprimento
  do prefixo `oem` e da extensão `.inf`. Oito nomes foram comparados
  em simulação de seleção, sem instalar o driver. O benchmark IPC
  nomeia a espera de conexão, o prazo de resposta de preview, o
  intervalo de leitura e o fator de idade do quadro. As versões
  anterior e atual entregaram quadros por consulta e assinatura.
- Os 22 literais restantes de formatos e utilitários abrangem três
  verificações independentes de layout AMR, 14 operações little-endian
  de RFC, SQU, SET e DRC, duas entradas na lista de trilhas da sessão,
  duas larguras de coluna no `amr_validator` e uma máscara da parte
  baixa do byte na saída hexadecimal do diagnóstico USB.
- Passaram os 71 testes selecionados com Qt e os 50 em headless,
  incluindo validação da seleção do driver, recuperação, exportação
  e relatórios.

## Cenários de replay USB

- As fixtures nomeiam o tamanho de 64 bytes do pacote, os oito slots
  de canal e os parâmetros temporais usados para montar os cenários.
  A geração dos bancos mantém a ordem little-endian e o preenchimento
  específico de cada cenário. A janela parcial explicita a largura
  física de seis canais, inclusive quando o pedido habilita cinco.
- Os bytes esperados de comandos e respostas continuam explícitos.
  No lote 47, os quadros de referência vêm da captura e os bancos
  conservam os valores ADC capturados. As contagens e tolerâncias
  das verificações continuam independentes do código do backend.
- A comparação de 24 cenários reproduziu 2.181 transações e 104.416
  bytes USB idênticos, incluindo a ordem e os metadados registrados.
  O cenário `RangeTiming` integrou a suíte normal. Passaram 56 testes
  selecionados com Qt e 56 em headless. As evidências ficam em
  `.work/tidy/numeric/usb-replay-scenarios-comparison/` e nos logs
  `ctest-usb-replay-scenarios-*.log`.
- A análise direcionada com os dois checks reduziu de 671 para 615
  os diagnósticos únicos em `tests/usb/usb_replay_test.cpp`. O
  inventário fica em `after-usb-replay-scenarios-targeted-unique.tsv`.

## Fluxos de serviço e interação no smoke Qt Quick

- Os prazos de configuração, transição e conclusão são locais aos
  cenários de inicialização, manutenção, leitura do gerador, replay,
  prévia, disparo único e gravação. A prévia mantém seu intervalo de
  polling de 10 ms. O teste de gravação continua aplicando 175 ms
  pela interface e conferindo o valor no controlador.
- As verificações de toque preservam 44 px como tamanho mínimo dos
  controles e 48 px para as ações do diálogo de sessão. Ambos são
  medidos nas coordenadas do layout Qt. O teste de leitura do gerador
  usa 1.440 posições e oito trilhas como referência independente.
  O caso SQU mantém 25 µs na entrada, 50 µs após a edição e o teste
  de rejeição da posição além do limite. A fórmula da sequência
  sintética e as verificações das posições vizinhas permanecem visíveis.
  [Dimensões de toque](consolidated-instrument-ui.md) · [Editor digital](digital-pattern-generator.md)
- O benchmark de replay identifica a semente 42, as 128 tentativas de
  busca e os prazos separados de abertura, busca e exportação. A
  medição de frames conserva o aquecimento de 1 s, os percentis,
  a reserva de 120 registros por segundo de ensaio e, quando ativados,
  os 12 toques com intervalo de 400 ms.
- A comparação executou frames e toque em 800×480 com um canal e
  1024×600 com oito. As duas versões concluíram 12 toques por
  resolução e rejeitaram durações de 0 e 121 s. O replay de seis
  blocos fez 108 buscas efetivas em cada versão e exportou os mesmos
  2.340 bytes de CSV, com 159 linhas de amostras. A comparação do
  fonte reexpandiu as 42 constantes e conferiu a sequência de tokens.
  Os logs ficam em `.work/tidy/numeric/quick-workflows-comparison/`.
- A análise direcionada com os dois checks passou de 390 para 300
  diagnósticos únicos no arquivo. O inventário fica em
  `after-quick-workflows-targeted-unique.tsv`. Os cinco testes
  selecionados de Qt Quick, serviço e renderização por software
  passaram. As fixtures de dados
  legados e LSREC, as tolerâncias de renderização e as assertivas de
  conversão de cursores continuam na fila de revisão deste arquivo.

## Contratos exercitados pelo teste do serviço local

- As máscaras dos cenários nomeiam os canais habilitados. A entrada
  de disparo local conserva seu índice de base zero e o disparo remoto
  conserva a tensão, a porcentagem anterior ao disparo e a numeração
  de canal usada na RPC. Os IDs e taxas da tabela USB, as seleções
  inválidas e as tolerâncias das comparações permanecem explícitos.
- O orçamento de 256 KiB é o mesmo na configuração, na leitura por Qt
  e na verificação de retenção. O teste também distingue a requisição
  inválida de 513 MiB, a espera pela atualização do orçamento, a
  observação de um serviço ocioso e o prazo de configuração. A página
  parcial mantém o deslocamento de 17 amostras. O caso de CRC nomeia
  os comprimentos de 64 e 36 bytes dos cabeçalhos e o offset de 24
  bytes do campo de tamanho do payload. A fixture ainda inverte um
  bit do primeiro byte do segundo payload e grava a assinatura
  `LSGAP01` explicitamente no caso de lacuna terminal.
  [Histórico e preview da RPC](local-service.md) · [Layout LSREC](lsrec-v2-integrity.md)
- A referência da forma de onda preserva 512 pontos de preview e
  distingue o bloco Triggered de 4.000 amostras da janela Roll com
  quatro blocos de 1.000. O caso Roll usa um tom de 1 kHz, separa o
  tamanho de FFT da janela efetiva e ainda confere, bit a bit, os
  dados de análise contra o arquivo gravado. A tolerância em Hz e a
  quantidade esperada de bins permanecem explícitas.
- O teste distingue o flush padrão de 250 ms, os overrides de 175 ms
  nos cenários Single e de reserva e o flush de 200 ms no caso de
  descarte de fila. O valor de reserva de disco continua grande o
  suficiente para exercitar a rejeição sem publicar arquivos.
- A análise direcionada reduziu de 169 para 80 os diagnósticos únicos
  no arquivo. Os literais restantes incluem dados e marcadores de
  fixtures, dimensões e tolerâncias de verificações, IDs de taxas,
  índices de canais e parâmetros únicos dos cenários. A comparação
  expandiu 32 constantes e conferiu 14.669 tokens. Passaram os 25
  testes selecionados de protocolo, integração Quick e serviço local.
  O contexto de cada ocorrência restante está em
  `after-local-service-fixtures-remaining.tsv`. O inventário direcionado,
  a comparação do fonte e o log dos testes ficam em `.work/tidy/numeric/`.

## Sinais de medição e corpus de compressão nos testes

- As fixtures de medição identificam a taxa de amostragem, a posição
  das transições, a extensão de cada janela e a inclinação das rampas.
  A rampa linear conserva 0,4 V por amostra. O caso de largura de pulso
  mantém subidas e descidas assimétricas e o caso triangular mantém a
  amostra inválida depois do trecho DC. As referências de RMS, largura,
  ciclo útil, período e tolerâncias continuam explícitas nas
  asserções. Os vetores pequenos e os valores ADC de saturação
  permanecem como dados das fixtures.
- Os casos de compressão identificam as máscaras contígua e esparsa,
  os blocos e as amostras por canal do corpus, os alvos em bytes de
  cada arquitetura e o orçamento de 8 KiB da rotação. O teste de divisão
  reaproveita a taxa e a largura já declaradas para sua fixture. Os
  casos de entropia, corrupção e metadados mantêm as sementes, máscaras
  de bits, bytes da mutação, vetores sintéticos e checagens de CRC.
  O teste do comparador nomeia o comprimento de 200.000 bytes e o
  índice da diferença, preservando a fórmula de preenchimento.
- A análise direcionada com os dois checks passou de 171 para 134
  ocorrências em medições e de 147 para 99 em compressão. O comparador
  do fonte reexpandiu 36 constantes em cada arquivo e verificou
  3.839 e 15.033 tokens, respectivamente. Passaram 65 testes Qt e 43
  headless, incluindo medições, compressão e integridade.
- Dez casos de compressão passaram com cada um dos executáveis antes
  e depois. Três artefatos somaram 200.103 bytes idênticos. Os seis
  arquivos LSREC de entrada coincidiram depois de fixar os timestamps
  de abertura e encerramento e recalcular os dois CRCs correspondentes.
  Os CRCs originais foram validados antes da normalização. A comparação
  bruta registrou 78 diferenças entre execuções. A igualdade dos seis
  arquivos normalizados cobre as entradas verificadas. Os resultados
  por arquivo ficam em `.work/tidy/numeric/measurement-compression-fixtures/`.

## Fixtures do gerador digital

- No upload USB, `TWO_CHUNK_PATTERN_POINTS` identifica a entrada de
  63 posições que cruza a fronteira de 62 estados por B8.
  `INITIAL_PERIOD_US` e `UPDATED_PERIOD_US` identificam os argumentos
  de 50 e 100 µs do cenário que exige que o segundo upload envie somente
  B9. Os bytes esperados, inclusive o contador little-endian de B9,
  permanecem explícitos. [Protocolo do gerador](../reverse-engineering/generator.md)
- A fixture de leitura BA distingue o tamanho da resposta de 64 bytes,
  a contagem de dois bytes no cabeçalho e as 62 posições do primeiro
  pacote. As entradas com 40 e 127 posições exercitam a leitura de um
  e de vários pacotes. A continuação truncada tem 63 bytes. Esses valores
  foram declarados localmente, independentes do decodificador.
- No editor, os parâmetros nomeados distinguem a trilha, o ponto de
  início e a largura do pulso. Os índices dos dentes ausentes e as
  contagens esperadas de 58 e 35 pulsos continuam explícitos. O padrão
  SQU usa o módulo da quantidade de estados de um byte e mantém a
  asserção independente de 2.926 bytes. As esperas de teste continuam
  em 6.000 ms para a condição e 20 ms entre consultas.
- A análise direcionada com LLVM 23.1.3 emitiu 130 e 92 diagnósticos
  únicos nos dois arquivos antes da alteração, e 108 e 81 depois.
  Ambos os checks foram habilitados. Cada ocorrência foi contada uma
  vez, mesmo quando o diagnóstico nomeava os dois checks. Com os headers,
  o total deduplicado caiu de 348 para 315, com 119 repetições em ambas
  as coletas. Essa medição usa dois arquivos do build Qt atual, com a
  calibração em andamento, e fica separada do balanço integral anterior.
  O build Qt concluiu e os 17 testes do gerador e dos padrões digitais
  passaram. Os logs são `generator-tests-before.log`,
  `generator-tests-after.log` e `ctest-generator-tests-qt.log`.

## Fixtures de pacotes USB e tabelas de calibração

- Os vetores das leituras B5/B6 e F7/F8/FA continuam byte a byte.
  As constantes locais dos testes dão nome ao comprimento, ao banco
  completo e ao deslocamento do último banco de amplitude. Os dois
  bancos de zero totalizam 128 bytes. Na tabela de amplitude, 128 bytes
  marcam o início da resposta de FA e 184 bytes são a extensão total.
  O zero capturado de CH1 na faixa de 20 V continua em 2.005 contagens.
  O cenário aplica 100 contagens de diferença e uma ponta 10×,
  mantendo as tensões esperadas nas asserções.
  [Leituras de EEPROM](../reverse-engineering/evidence-log.md#evidência-ev-013-leitura-de-tabelas-de-calibração-da-eeprom-0xb50xb6-e-0xf70xf80xfa)
- As fixtures de Roll e Scan distinguem a palavra que completa uma
  largura ímpar e a palavra auxiliar exclusiva do Roll. As referências
  independentes de 4.012 palavras/s no Roll e 800 palavras/s no Scan
  vêm da descrição do protocolo. Os bytes de preenchimento e da linha
  truncada ficam junto aos vetores. [Modos contínuos](../reverse-engineering/usb-protocol.md)
- O payload B8 de 62 posições e as 62 posições da primeira resposta
  BA têm declarações locais separadas. Em BA, a capacidade resulta
  dos 64 bytes da resposta menos os dois bytes de comprimento. Os
  casos de fronteira, os vetores hexadecimais de captura, a contagem
  esperada de amostras e os bytes dos ACKs permanecem explícitos.
  [Protocolo do gerador](../reverse-engineering/generator.md)
- A análise direcionada com LLVM 23.1.3 caiu de 78 para 66 ocorrências
  em `protocol_test.cpp` e de 42 para 17 em `calibration_test.cpp`.
  Com os headers, são 198 para 161 ocorrências únicas, com 72
  repetições nas duas coletas. Os dois checks emitem um único aviso
  por ocorrência neste recorte. As ocorrências restantes incluem
  valores de saturação e corrupção, bytes de pacote, códigos ADC
  sintéticos, comprimentos e índices de fixtures de fronteira.
  Os 28 testes direcionados passaram no build Qt Windows e no Linux
  via WSL2. Os logs são `protocol-fixture-review-before.log`,
  `protocol-fixture-review-after.log`,
  `ctest-protocol-fixture-review-qt.log` e
  `ctest-protocol-fixture-review-linux.log`.

## Fixtures de RPC e visualização do histórico

- Nos testes do codec RPC, a semente 1.234, as 20.000 entradas e o
  limite de 96 bytes identificam o cenário determinístico de dados
  sintéticos. A moldura inválida mantém o byte de versão no offset 4,
  o tipo no offset 5 e preenche os quatro bytes de comprimento a
  partir do offset 16. A fixture declara esses offsets separadamente
  do parser. O limite de 2 bytes exercita a rejeição do payload de
  4 bytes pelo montador. [Enquadramento binário](rpc-refactoring.md)
- O teste de preview usa uma janela de 4.000 amostras dividida em
  1.000 e 3.000. O limite de tamanho fica expresso em bytes de amostras
  float32, bytes de índices u32 e um orçamento de 1.024 bytes para os
  metadados da fixture. A igualdade de tamanho entre um float e um
  índice pertence a campos independentes. No histórico, a mesma
  sequência associa a página disponível à sua entrada no intervalo.
- Os vetores de referência little-endian, os IDs esperados, os bytes
  malformados e os valores sintéticos de ida e volta continuam
  explícitos. LLVM 23.1.3 registrou 35 para 24 ocorrências em
  `rpc_wire_test.cpp` e 36 para 28 em `rpc_contracts_test.cpp`.
  Com os headers, são 91 para 72 ocorrências deduplicadas e uma
  repetição em cada coleta. Os 11 testes passaram no build Windows e
  no Linux via WSL2. Os logs são `rpc-fixture-review-before.log`,
  `rpc-fixture-review-after.log`, `ctest-rpc-fixture-review-qt.log` e
  `ctest-rpc-fixture-review-linux.log`.

## Fixtures de memória e concorrência no histórico

- O cenário de orçamento de 512 KiB identifica a taxa de 100 kSa/s,
  a cadência de blocos de 10 ms, os oito canais de 1.000 amostras
  e a consulta limitada a 16 blocos. O teste de concorrência usa
  200 kSa/s e blocos de 500 amostras espaçados por 5 ms. A cadência
  de publicação é um parâmetro separado da duração das amostras.
  Também aparecem nomeados os 3.000 blocos produzidos, o yield
  a cada 100 blocos e os tamanhos das leituras dos dois consumidores.
- O cenário de reciclagem distingue 64 blocos de oito canais com
  4.000 amostras por canal dos blocos seguintes de um canal com
  1.000 amostras. As asserções mantêm a última sequência esperada
  de 163 e o limite inferior de 90% da capacidade estimada. Os
  cenários com blocos retidos por leitores mantêm o orçamento de
  1 MiB e nomeiam os tamanhos de cada publicação. A asserção do
  custo mínimo de 1.000.000 bytes para o bloco destacado continua
  explícita. [Contabilidade do histórico](local-service.md)
- LLVM 23.1.3 registrou 81 para 58 ocorrências em
  `tests/acquisition/block_pool_test.cpp`. Com os headers, são
  153 para 130 ocorrências, sem repetições em ambas as coletas.
  Os 13 testes passaram no build Windows e no Linux via WSL2.
  Os logs são `history-fixture-review-before.log`,
  `history-fixture-review-after.log`, `ctest-history-fixture-review-qt.log`
  e `ctest-history-fixture-review-linux.log`.

## Fixtures de aquisição, cancelamento e replay AMR

- A espera por mudança de estado tem prazo de cinco segundos e
  consulta a cada cinco milissegundos. A espera pelo primeiro poll de
  disparo tem prazo de dois segundos. O transporte do teste avança
  seu relógio simulado em 100 ms por poll. Esses intervalos pertencem
  ao cenário de teste e continuam independentes dos tempos do backend.
- A recuperação do fluxo sintético usa linhas de seis bytes em Roll
  e quatro em Scan, dez amostras por canal antes e depois da lacuna
  e uma leitura que começa na última amostra anterior à lacuna.
  Os opcodes, as palavras ADC esperadas, os números de sequência
  confirmados e os marcadores CSV permanecem explícitos.
- A janela Triggered do PCAP tem oito canais, 16 bytes por linha
  e 250 amostras de cada canal por banco. A fixture continua
  reconstituindo cada palavra little-endian e verificando 500
  amostras por canal. O simulador distingue o lote Roll de 1.000
  amostras e as 16 amostras do arquivo AMR triangular. No teste de
  parada, 750 ms é o limite de latência da parada e 900 ms é o
  limite inferior do intervalo entre lotes Roll.
  [Geometria das janelas USB](../reverse-engineering/usb-protocol.md)
- LLVM 23.1.3 registrou 35 para 25 ocorrências no teste da máquina
  de estados e 6 para 2 no teste do simulador. Com os headers,
  são 148 para 134 ocorrências únicas, com 20 repetições em
  cada coleta. Os 22 testes passaram no build Windows e no Linux
  via WSL2. Os logs são
  `acquisition-fixture-review-before.log` e
  `acquisition-fixture-review-after.log`,
  `ctest-acquisition-fixture-review-qt.log` e
  `ctest-acquisition-fixture-review-linux.log`.

## Fixtures de durabilidade, recuperação e memória da fila

- Os arquivos de teste têm oito canais, 100 amostras float32 por
  canal, taxa de 50 kSa/s e timestamps espaçados por 20 ms.
  Os offsets independentes usam o cabeçalho de arquivo de 64 bytes
  e blocos de 3.236 bytes (36 de cabeçalho e 3.200 de payload).
  O CRC de bloco fica no offset 32 e o timestamp de host no
  offset 12. As mutações mantêm os mesmos bytes e posições.
  [Formato LSREC](recording-format.md)
- O caso histórico `FaultTruncationMidBlockHeader` corta 15 bytes
  no fim do último payload. Esse caso cobre um payload truncado.
  O outro corte remove 500 bytes. O caso que zera o timestamp
  também invalida o CRC do bloco, pois o cabeçalho entra no CRC
  desde a V3. Sua asserção confirma que a recuperação devolve blocos
  válidos, sem isolar a validação de tempo.
- Nos testes da fila, as dimensões da carga separam os blocos em
  espera, os canais ativos e as amostras por canal. As verificações
  acompanham os bytes em trânsito e os bytes retidos após a
  drenagem. No teste com preview lento, a janela de 512 pontos
  é independente dos 500 pontos por canal produzidos em cada
  bloco. No ensaio repetido de orçamento, cada ciclo espera dez
  recusas antes da drenagem e usa 4.000 pontos por canal.
- LLVM 23.1.3 registrou 31 para 12 ocorrências em
  `capture_durability_and_faults_test.cpp` e 43 para 37 em
  `recording_queue_control_test.cpp`. Com os headers, são 177
  para 152 ocorrências únicas, com 48 repetições em cada coleta.
  Os 30 testes passaram no build Windows e no Linux via WSL2.
  Os logs são `durability-fixture-review-before.log`,
  `durability-fixture-review-after.log`,
  `ctest-durability-fixture-review-qt.log` e
  `ctest-durability-fixture-review-linux.log`.

## Fixtures de análise automotiva e plano XY

- A ignição secundária sintética usa 100 kSa/s. A carga começa no
  índice 200, o disparo ocorre no 500, a queima termina antes do
  índice 650 e o trecho oscilatório vai até o 750 exclusivo.
  As rodas CKP distinguem posições por volta e dentes presentes.
  A roda 60-2 tem 60 posições e 58 dentes, enquanto a 36-1 tem
  36 posições e 35 dentes. A conversão de RPM usa 60 segundos
  por minuto. Os limites de aceitação de RPM, tensão e tempo
  continuam como referências independentes nas asserções.
  [Análise automotiva](automotive-analysis-pipeline.md)
- A fixture do injetor usa 50 kSa/s, alimentação de 13,8 V e
  injeção entre os índices 250 e 400 exclusivo. O primeiro valor
  de flyback está no índice de corte. Os três valores do pico e
  os limites esperados permanecem explícitos.
- No plano XY, os casos de Lissajous usam um tom de 50 Hz.
  Os testes identificam a amplitude comum dos sinais e o ângulo
  intermediário em radianos. Na integração, as amplitudes de
  tensão e corrente ficam em constantes com unidades distintas.
  As fases esperadas em graus, tolerâncias, valores dos pontos
  nos gaps e amostras de teste permanecem independentes.
  [Plano XY](xy-mode.md)
- A coleta LLVM 23.1.3 passou de 79 para 57 ocorrências em
  `automotive_analyzer_test.cpp` e de 75 para 50 em
  `xy_plot_test.cpp`. Com os headers, são 273 para 226
  ocorrências únicas, com 119 repetições em cada coleta.
  No build Qt Windows, passaram os 18 casos padrão que executaram
  as asserções. Os dois AMR opcionais foram executados separadamente:
  ignição passou e injeção falhou na asserção `diag_real.valid`
  antes e depois. As macros auxiliares XY escrevem falhas no log,
  então a verificação incluiu a saída detalhada e confirmou a
  ausência dessas mensagens. Os logs ficam em
  `analysis-fixture-review-{before,after}.log`,
  `ctest-analysis-fixture-review-qt.log` e
  `ctest-analysis-fixture-vendor-{before,after}.log`.

## Fixtures de persistência de sessões e relatórios

- Na sessão, as 720 posições CKP determinam tanto a contagem
  serializada quanto o comprimento do padrão. A fixture reaproveita
  o vetor de níveis iniciais já usado na sessão com importação SQU.
  A referência preserva o índice da lacuna e a extensão de
  40.000 amostras, com verificações independentes da taxa, da
  amostra final e da saída do gerador desligada. Os prazos de
  3.000 e 8.000 ms pertencem ao início e ao término do processo
  filho. O timestamp de 9.007.199.254.740.993 ns fica acima de
  `2^53`, de modo que o teste verifica sua preservação exata
  após serialização e restauração.
  [Persistência de sessões](session-persistence-and-migration.md)
- No relatório, o conjunto padrão tem 2.000 pontos a 100 kSa/s.
  A senoide de 1 kHz e a onda quadrada de 500 Hz têm amplitudes
  e geometria próprias. A janela de inspeção de pixels distingue
  as margens do gráfico, o recuo da borda e a margem de oito pixels
  ao redor do ponto médio. A fixture de CSV identifica os limites
  temporais entre amostras e a taxa de 2,4 MSa/s, preservando os
  timestamps esperados como texto para conferir o arredondamento.
  [Relatórios e exportação](reporting-and-export.md)
- LLVM 23.1.3 registrou 98 para 88 ocorrências em
  `session_document_test.cpp` e 97 para 72 em
  `report_generator_test.cpp`. Com os headers, são 314 para
  279 ocorrências únicas e 119 repetições em cada coleta.
  Os 21 testes passaram no build Qt Windows. Os logs são
  `presentation-fixture-review-before.log`,
  `presentation-fixture-review-after.log` e
  `ctest-presentation-fixture-review-qt.log`. A reexecução conjunta
  dos seis grupos de apresentação já revisados obteve 56 casos
  aprovados e dois AMR opcionais pulados. A saída detalhada ficou
  em `ctest-presentation-checkpoint-qt.log`, sem mensagens de
  falha das asserções auxiliares XY.

## Fixtures de referência e correções de medida

- A referência capturada usa 2.000 amostras a 100 kSa/s, tom
  de 1 kHz e amplitude de 2 V. O timestamp do host acima
  de `2^53` e a duração da lacuna ficam identificados em
  nanossegundos. As asserções de frequência, Vpp e extremos
  mantêm os valores de referência explícitos.
- O teste de gravação RFC distingue o índice da lacuna, a
  quantidade de pontos e a excursão da rampa em volts. A
  verificação independente continua exigindo 2.008 bytes,
  incluindo oito de cabeçalho e dois por amostra. O cursor
  reaproveita `CursorEngine::REFERENCE_SOURCE_INDEX` para
  selecionar a referência e mantém a asserção do índice 9.
  [Formato RFC e cursores de referência](reference-trace-rfc.md)
- Nos testes de medida, a senoide após o mínimo inicial usa
  período de 100 amostras e amplitude de 500 contagens.
  A ignição distingue o começo da rampa, as 150 amostras
  da linha de queima e as 100 da oscilação final. A faixa de
  escalas de exibição em V/div e as tolerâncias de resultado
  físico permanecem explícitas nas verificações.
- LLVM 23.1.3 registrou 62 para 36 ocorrências em
  `reference_trace_test.cpp` e 52 para 28 em
  `measurement_corrections_test.cpp`. Com os headers, são
  237 para 187 ocorrências únicas, com 119 repetições em cada
  coleta. Os 22 testes de referência, correções de medida e
  cursores passaram no Qt Windows. Na reexecução do conjunto
  headless no WSL2, 328 testes passaram e o teste de localidade
  com vírgula decimal foi pulado. Os logs são
  `reference-fixture-review-before.log`,
  `reference-fixture-review-after.log` e
  `ctest-reference-fixture-review-qt.log`. A suíte headless
  consta em `ctest-reference-checkpoint-linux.log`.

## Replay de interrupções em Roll, Scan e Triggered

- Na leitura interrompida de Roll e Scan, a consulta anuncia
  128 bytes e a segunda drenagem devolve somente 32. O teste
  verifica as linhas completas da primeira drenagem e os bytes
  ainda não publicados. No Roll de dois canais, cada linha soma
  seis bytes, com um campo auxiliar após as duas amostras.
- O teste de parada em Roll compara um pacote de 64 bytes com
  72 bytes alinhados ao fim de uma linha após a segunda drenagem.
  Em Scan, a consulta anuncia 62 bytes para exercitar uma linha
  parcial. No disparo, o replay distingue a resposta curta do
  segundo banco do pacote completo e nomeia a primeira sequência
  a descartar. Os números de quadro e os valores ADC esperados
  continuam explícitos. [Protocolo de aquisição](../reverse-engineering/usb-protocol.md)
- Na análise direcionada com LLVM 23.1.3 e os dois checks,
  `usb_replay_test.cpp` passou de 697 para 690 ocorrências.
  Com os headers, são 772 para 765 ocorrências únicas. A
  coleta parte da árvore que já inclui os testes da calibração
  manual. Os logs são `usb-stream-fixture-review-before.log`
  e `usb-stream-fixture-review-after.log`. Os 28 testes de replay
  passaram no Windows e no Linux via WSL2. A comparação
  instrumentada dos cinco casos modificados confirmou igualdade
  de 152 transações e 1.305 bytes USB, com números de quadro,
  tempos e ordem registrados. Os registros e o comparador estão
  em `.work/tidy/numeric/usb-stream-fixture-comparison/`. Os
  testes constam em `ctest-usb-stream-fixture-review-{qt,linux}.log`.

## Fixtures Qt Quick de cursores, exportação e recuperação

- O recorte CSV usa cinco amostras a 1 kSa/s. A seleção de
  1,5 a 3,5 ms exige as linhas correspondentes a 2 e 3 ms.
  A seleção de 20 a 30 ms exercita o erro de intervalo sem
  amostras e a preservação do CSV anterior. O índice do formato
  corresponde ao item CSV no seletor QML, e o CSV esperado
  continua explícito na verificação.
- A conversão de cursores verifica ida e volta em coordenadas
  normalizadas com tolerância de `1e-4`. A tolerância de
  tensão continua em 0,01 V e os valores esperados em volts
  permanecem independentes. O gesto de pinça identifica
  a meia distância inicial de 24 px, o passo de 10 px e
  os 20 ms entre eventos.
- A integração com o serviço separa os prazos de prévia,
  gravação, manutenção, disparo único e desligamento.
  A recuperação de sessão usa um cabeçalho cortado em 32 bytes.
  A fixture binária LSREC de replay mantém o cabeçalho, os
  dois blocos de 4.000 amostras e a cauda incompleta. Os
  comprimentos de 60 e 32 bytes correspondem aos prefixos
  do cabeçalho de arquivo e de bloco usados pelo CRC.
  [Formato LSREC](recording-format.md)
- LLVM 23.1.3 registrou 300 para 281 ocorrências em
  `quick_smoke_test.cpp` e 27 para 6 em
  `quick_service_integration_test.cpp`. Com os headers, são
  455 para 415 ocorrências únicas, com 47 repetições
  em cada coleta. Os cinco testes passaram no build Qt Windows,
  incluindo o smoke com renderização por software e os três
  fluxos do serviço. Os logs são `quick-fixture-review-before.log`,
  `quick-fixture-review-after.log` e
  `ctest-quick-fixture-review-qt.log`.

## Fixtures de FFT assíncrona e entradas dos canais matemáticos

- Na FFT, o teste posiciona o tom no bin coerente 20 e
  solicita envelopes de 16 e 32 colunas. Os limites esperados
  de magnitude, Nyquist e densidade do envelope seguem como
  referências explícitas. O caso de vazamento espectral mede
  a 15 bins do pico. O teste com taxa indisponível tem uma janela
  de 1.024 amostras, avanço de fase de 0,1 rad por amostra e
  espera de até dez segundos pelo cálculo pendente.
- A janela de Nyquist distingue as 256 amostras de entrada,
  a transformada de 512 pontos e a lacuna no índice 128.
  Os valores da frequência, da duração e o número de bins
  esperados mantêm as expressões independentes. No teste de
  reconfiguração, o tom tem período de 64 amostras.
- Os canais matemáticos identificam as entradas em V, mV e A,
  o denominador quase nulo, o deslocamento da rampa e o operando
  finito que causa overflow na multiplicação. Os vetores com
  infinito, zeros com sinal e as saídas esperadas permanecem
  visíveis na fixture. [Canais matemáticos](math-channels.md)
- LLVM 23.1.3 registrou 68 para 60 ocorrências em
  `fft_integration_test.cpp` e 77 para 68 em
  `math_channels_test.cpp`. Com os headers, são 264 para
  247 ocorrências únicas, com 119 repetições em cada coleta.
  A comparação com `HEAD` reexpandiu 20 constantes e conferiu
  10.014 tokens de C++. Os 42 testes registrados de FFT, canais
  matemáticos e DSP passaram no Windows. A função
  `test_division_does_not_count_missing_numerator_as_zero_division`
  carece de registro no GTest e fica fora da contagem.
  Os logs são `dsp-fixture-review-{before,after}.log`,
  `dsp-fixture-review-token-comparison.log` e
  `ctest-dsp-fixture-review-qt.log`.

## Resumos dos benchmarks de pipeline e renderização

- O resumo do pipeline passa a localizar as medianas de A−B
  e XY pelo índice capturado no início de cada carga. A saída
  continua selecionando as mesmas quatro cargas, inclusive
  A−B com 50.000 e 250.000 amostras. As larguras das colunas
  e os limites de caracteres dos números foram nomeados.
  As larguras existentes permanecem idênticas, inclusive
  as diferentes larguras de título e valor no renderer.
- A comparação entre binários confirmou 26 cargas em Float32
  de um canal e 26 em Raw16 de oito canais, com contadores
  idênticos. Os quatro LSREC passaram na verificação dos 1.000
  blocos. A comparação binária ignorou os timestamps de abertura
  e fechamento e os respectivos CRCs. As nove cargas do renderer
  mantiveram as mesmas contagens de vértices. A verificação
  também confirmou os offsets dos títulos e as posições das
  medianas no resumo do pipeline contra o JSON da mesma execução.
- LLVM 23.1.3 registrou 24 para quatro ocorrências no pipeline
  e 27 para cinco no renderer. Com os headers, são 158 para
  116 ocorrências únicas, com 17 repetições em cada coleta.
  As ocorrências restantes incluem a matriz explícita de cargas,
  os coeficientes elementares da senoide e da mediana e os
  valores de preenchimento dos buffers. Os três testes de
  benchmark passaram no Windows, e os dois perfis do pipeline
  passaram no Linux via WSL2. Os logs são
  `bench-fixture-review-{before,after}.log`,
  `benchmark-summary-comparison.log` e
  `ctest-bench-fixture-review-qt.log` e
  `ctest-bench-fixture-review-linux.log`.

## Fixtures binárias de SQU, RFC e integridade LSREC

- A ida e volta SQU identifica o passo de 125,5 µs, a extensão
  de 60 posições, a trilha alternada até a posição 58 exclusiva
  e a trilha em nível alto nas primeiras 30 posições. Na fixture
  RFC, 512 é a quantidade de amostras, 2.048 é o zero ADC, e
  a senoide tem amplitude de 500 contagens e período de 64
  amostras. Os bytes little-endian dos cabeçalhos e seus
  tamanhos esperados continuam explícitos.
  [Formatos legados](../reverse-engineering/legacy-formats.md)
- No LSREC, as fixtures de quatro canais distinguem a taxa
  agregada de 100 kSa/s e a taxa de 25 kSa/s por canal. Os
  timestamps têm passo de 10 ms, independente da duração calculada
  do payload. O caso de inversão insere um timestamp inferior e
  recalcula o CRC para exercitar a verificação de ordem.
  A fixture de truncamento remove 100 bytes do fim do arquivo,
  incluindo o trailer. A validação de CRC usa deslocamentos
  de 0 a 7 bytes e cargas de 0 a 64 bytes. O polinômio IEEE
  continua escrito no cálculo de referência independente.
  [Formato LSREC](recording-format.md)
- No código de produção, os literais restantes auditados em
  AMR, RFC, SQU, DRC e SET expressam os tamanhos das asserções
  de layout, deslocamentos little-endian de 8 e 16 bits, ou
  a máscara de um byte. Os três tamanhos de gerador aceitos
  em sessões (3, 5 e 8 trilhas) continuam agrupados no próprio
  predicado. As duas larguras no validador AMR pertencem à
  apresentação da saída de texto.
- LLVM 23.1.3 registrou 54 para 46 ocorrências em
  `legacy_formats_test.cpp` e 48 para 26 em
  `lsrec_integrity_test.cpp`. Com os headers, são 168 para
  138 ocorrências únicas, com 21 repetições nas duas coletas.
  A reexpansão conferiu o tipo dos literais e 17.745 tokens
  de C++ após expandir 24 constantes. Os 31 testes passaram
  no Windows e no Linux via WSL2. Os logs são
  `binary-fixture-review-{before,after}.log`,
  `binary-fixture-review-token-comparison.log` e
  `ctest-binary-fixture-review-{qt,linux}.log`.

## Fronteiras de gravação e replay indexado

- A fixture Raw16 distingue 1.000 palavras/s agregadas de
  500 amostras/s por canal. Ela usa a máscara `0x81` para
  CH1 e CH8, a última contagem ADC válida (4.095), uma
  contagem fora da faixa (4.096) e a contagem central (2.048).
  Na prévia, a atenuação 10× e o offset de exibição são
  independentes dos códigos ADC usados como entrada.
- Na prévia de retomada, o timestamp do host, o instante de
  chegada e a duração da lacuna estão nomeados em nanossegundos.
  A quantidade de blocos, os índices de sequência e os valores
  de tensão esperados permanecem explícitos nas verificações.
- O teste de extremos do índice situa os picos nas amostras
  16.383 e 16.384, de lados opostos de uma fronteira de leitura
  de 64 KiB para Float32. A janela usa um orçamento de cache de
  4.096 bytes. Na fixture da varredura parcial, os blocos têm 64
  amostras por canal e só o segundo inclui cauda ADC. Os
  índices dos picos no replay multissegmento e o tamanho do
  primeiro bloco no teste de timestamps também estão nomeados.
  [Leitura e integridade LSREC](recording-format.md)
- LLVM 23.1.3 registrou 51 para 36 ocorrências em
  `capture_recording_test.cpp` e 35 para 27 em
  `indexed_capture_replay_test.cpp`. Com os headers, são 193
  para 170 ocorrências únicas, com 49 repetições nas duas
  coletas. A reexpansão das 22 constantes confirmou 21.484
  tokens equivalentes. Os 38 testes passaram no Windows e no
  Linux via WSL2. Os logs são
  `capture-replay-fixture-review-{before,after}.log`,
  `capture-replay-fixture-token-comparison.log` e
  `ctest-capture-replay-fixture-review-{qt,linux}.log`.

## Grupos Pack12, planos de bits e limite do varint colunar

- `PACK12_SAMPLES_PER_PAIR` e `PACK12_BYTES_PER_PAIR` descrevem
  as duas amostras armazenadas em três bytes. O par determina o tamanho
  do buffer e o avanço dos dois cursores. As máscaras e os deslocamentos
  explícitos mostram onde cada nibble cai e quais bits de preenchimento
  devem ser zero quando a contagem é ímpar.
- Os filtros Raw16 e Float32 reutilizam `SAMPLES_PER_PLANE_BYTE`
  na divisão que localiza o byte e no resto que localiza o bit. A
  divisão e o resto por oito operam sobre o mesmo índice sem sinal
  dos deslocamentos e máscaras anteriores.
- No diretório colunar, `SIGN_BIT_SHIFT` segue a largura de magnitude
  de `int64_t` no ZigZag. O varint deriva o último deslocamento e o
  limite de bytes da largura de `uint64_t` e de `VARINT_PAYLOAD_BITS`.
  `LAST_U64_VARINT_OVERFLOW_MASK` exclui o único bit de carga útil que
  cabe no décimo byte. A regra de continuação continua expressa por
  `VARINT_CONTINUATION_BIT`. Os deslocamentos little-endian explícitos
  indicam o byte selecionado em cada operação.
- O LLVM 23.1.3 registrou 28 para 26 ocorrências em
  `reversible_filters.cpp` e 14 para 12 em `columnar_meta.cpp`.
  Com os headers, foram 86 para 82 diagnósticos únicos, com 17
  repetições em cada coleta. Os 22 testes de compressão passaram no
  Windows e no Linux via WSL2. Três fixtures instrumentadas produziram
  os mesmos 123.396 bytes codificados, cobrindo filtros Raw16, Float32
  e o diretório em quatro layouts e três estratégias de CRC. A comparação
  dos 256 valores possíveis para o décimo byte do varint também confirmou
  as mesmas decisões de aceitação e os mesmos valores de saída.
  As evidências estão nos logs `compression-layout-review-{before,after}.log`,
  `ctest-compression-layout-review-{windows,linux}.log` e
  `compression-layout-byte-comparison.log`.

## Fixtures de DSP e corpus diferencial de medições

- Os testes de pulso e FFT nomeiam as taxas de amostragem, os níveis de
  tensão e o intervalo do teste de subida. A escala ADC da chamada
  de Vpp fica explícita em `ADC_FULL_SCALE_CODE`. As amostras pequenas,
  os índices esperados, os coeficientes das fórmulas e as tolerâncias
  das verificações diretas continuam legíveis como literais.
- O corpus analítico explicita o tamanho da captura, as taxas e os níveis
  das rampas e dos sinais com clipping. Os valores de duty cycle de 20%
  e 80% continuam visíveis nas chamadas e nas verificações independentes.
  O cálculo esperado da amplitude em contagens usa os mesmos literais
  de escala e faixa, independentes do gerador de sinais.
- No corpus diferencial, `INPUT_VOLTS_PER_COUNT` mantém o tipo `float`
  usado para gerar o vetor de entrada de 1 mV por contagem.
  `EXPECTED_VOLTS_PER_COUNT` mantém a aritmética em `double` para os
  valores esperados. `FREQUENCY_RELATIVE_TOLERANCE` expressa a margem
  de 0,1% de frequência. O header compartilhado com o probe do fabricante
  nomeia a taxa padrão, o tamanho das capturas, as amplitudes das
  senoides em contagens e o meio período da onda quadrada, preservando
  os níveis esperados, os dados de extremo e a lista de períodos.
  [Corpus de comportamento](../reverse-engineering/behavior-corpus.md)
- O LLVM 23.1.3 registrou 41 para 28 ocorrências em `dsp_test.cpp`,
  32 para 4 em `behavior_corpus_test.cpp` e 33 para 19 no header
  `vendor_measurement_signals.hpp`. Com os demais headers, são
  158 para 103 diagnósticos únicos e 17 repetições em ambas as coletas.
  A reexpansão das 44 declarações confirmou 4.817 tokens equivalentes.
  Os sete casos compartilhados com o probe produziram os mesmos
  44.353 bytes de amostras e metadados serializados para comparação.
  O JSONL resultante da execução histórica manteve seu SHA-256 registrado.
  Os 21 testes de DSP e do corpus passaram no Windows e no Linux via WSL2.
  As evidências estão em `dsp-corpus-fixture-review-{before,after}.log`,
  `dsp-corpus-fixture-comparison.log` e
  `ctest-dsp-corpus-fixture-review-{windows,linux}.log`.

## Envelope de prévia e exportação em fluxo

- As fixtures da prévia nomeiam o nível de fundo, os impulsos que
  precisam sobreviver à decimação, a taxa e o timestamp do lote e o
  orçamento de pontos da saída com lacunas. Os índices dos impulsos
  e das lacunas continuam explícitos para mostrar quais posições da
  janela são exercitadas.
- A prévia Raw16 distingue resolução nominal do ADC em volts por
  contagem, ganho, zero em contagens, tara na unidade da saída e
  atenuação da sonda. Os códigos de entrada e as duas correntes
  esperadas depois da conversão e da inversão permanecem literais.
- A exportação explicita os timestamps dos blocos e segmentos, o
  avanço de fase da senoide, o incremento do nível entre canais e
  a máscara de CH1 e CH3. O teste de localidade usa 150 casas para
  acionar a formatação por stream, acima da faixa do buffer usado
  por `to_chars`. O Scope CSV distingue 500 µs/div aceitos de
  550 µs/div rejeitados. As amostras pequenas e os valores esperados
  de metadados e de conteúdo CSV continuam explícitos.
- O LLVM 23.1.3 registrou 25 para 10 ocorrências em
  `preview_envelope_test.cpp` e 21 para 5 em `streaming_export_test.cpp`.
  Com os headers, foram 153 para 122 diagnósticos únicos, com 17
  repetições em cada coleta. Os 28 testes passaram no Windows e no
  Linux via WSL2. Vinte casos instrumentados produziram os mesmos
  797.143 bytes registrados, incluindo arquivos exportados, amostras
  de prévia, posições e resultados das operações.
  As evidências estão em `preview-streaming-fixture-review-{before,after}.log`,
  `preview-streaming-fixture-review-comparison.log` e
  `ctest-preview-streaming-fixture-review-{windows,linux}.log`.

## Tolerâncias e janelas das vinte medições

- A senoide agrupa as tolerâncias de tensão, do envelope, dos
  tempos de período e largura, e do duty cycle em pontos
  percentuais. As amplitudes esperadas, as fórmulas analíticas
  de RMS e as verificações de frequência continuam explícitas.
- A rampa linear e o triângulo nomeiam as tolerâncias de tempo de
  transição. No triângulo, a tolerância das medições de lote é
  `float` e a das chamadas diretas é `double`, conforme os
  literais originais. A amplitude depois da lacuna e a tolerância
  de RMS por ciclo têm papéis distintos.
- Na janela de estatísticas com lacunas, o infinito permanece na
  amostra 39 e o nível negativo na amostra seguinte. Os códigos
  ADC da fixture de saturação e as verificações da saída do
  controlador continuam como referências explícitas.
- O LLVM 23.1.3 registrou 134 para 103 ocorrências no fonte e
  253 para 222 diagnósticos únicos com os headers. A reexpansão
  das 15 constantes confirmou 3.634 tokens equivalentes.
  Das 103 ocorrências restantes, 82 são operandos ou tolerâncias
  de asserções. As outras 21 pertencem a fórmulas analíticas e a
  vetores curtos de entrada.
  Os 13 testes passaram no Windows com Qt 6.7.0 e no Linux via
  WSL2 com Qt 6.4.2.
  As evidências estão em `twenty-measurements-fixture-review-{before,after}.log`
  e `twenty-measurements-fixture-token-comparison.log`, com as decisões
  em `twenty-measurements-fixture-review-after-literal-decisions.tsv`
  e os resultados em `ctest-twenty-measurements-fixture-review-{windows,linux}.log`.

## Posições e unidades nas fixtures de cursores

- Os modos vertical e horizontal nomeiam as posições de entrada em
  segundos e volts. O modo cruzado usa amperes para verificar a
  unidade exibida. Os deltas, as frequências e as strings esperadas
  continuam independentes dessas entradas.
- A proteção de inverso de zero usa a mesma posição para ambos os
  cursores. A fixture de lacunas distingue as posições antes e depois
  do buffer e a posição válida a 1 ms. Os valores das cinco amostras
  e a fórmula da senoide usada para conferir a interpolação continuam
  explícitos.
- As tolerâncias de tensão no acompanhamento e de tempo na integração
  do controlador agrupam as comparações da mesma grandeza. O LLVM
  23.1.3 registrou 55 para 33 ocorrências no fonte e 174 para 152
  diagnósticos únicos com os headers. Entre as 33 ocorrências
  preservadas, 27 são entradas de asserções, três pertencem a fórmulas
  e três a um vetor curto de amostras. A reexpansão das 15 constantes
  confirmou 2.141 tokens equivalentes. Os sete testes passaram no
  Windows e no Linux via WSL2.
- A suíte de apresentação no Linux registrou 133 testes aprovados,
  duas fixtures AMR opcionais puladas e uma falha de
  `LocalServiceTest.RoundTripAndLimits`, reproduzida isoladamente.
  O handshake anuncia `acquisition.usb_calibration` e
  `acquisition.prepare_usb_calibration` das alterações de calibração
  do workspace, e a asserção ainda compara com a lista anterior.
  As evidências estão em `cursor-system-fixture-review-{before,after}.log`,
  `cursor-system-fixture-token-comparison.log`,
  `ctest-cursor-system-fixture-review-{windows,linux}.log` e
  `ctest-cursor-checkpoint-linux-{presentation,service-retry}.log`.

## Taxas, retenção e tempos nas fixtures do serviço local

- Os IDs de taxa do Scan e do Roll reaparecem nas configurações
  aceitas, nas combinações rejeitadas e nos comandos de edição da
  interface. As asserções que conferem os IDs anunciados e as
  taxas por canal continuam com valores explícitos.
- A fixture nomeia a janela de observação de 300 ms de um peer
  ocioso, as 1.000 amostras do deskew, a FFT ao vivo de 4.096
  amostras, o orçamento de histórico de 1 MiB e os 125 ms de
  recuperação USB armazenados em nanossegundos.
- A gravação com lacuna terminal mantém a assinatura explícita
  e nomeia seus oito bytes. Os três segmentos da sessão usam
  50 kSa/s. O segmento vazio reutiliza `CH2_CH8_MASK` do
  cenário de seleção de canais.
- A lista esperada pelo teste de handshake inclui os dois métodos
  da calibração USB já anunciados pelo serviço. A comparação
  exata do conjunto de métodos e eventos continua válida.
- O LLVM 23.1.3 registrou 80 para 59 ocorrências no fonte e
  199 para 178 diagnósticos únicos com os headers. A reexpansão das
  nove constantes, contabilizando à parte os dois métodos do
  handshake e a máscara reaproveitada, confirmou 13.608 tokens
  equivalentes. Os logs de análise e equivalência são
  `local-service-fixture-followup-{before,after}.log` e
  `local-service-fixture-followup-token-comparison.log`.
- O Windows aprovou os dois testes selecionados de serviço local.
  No Linux via WSL2, a suíte de apresentação aprovou 134 de 136
  casos, com duas fixtures AMR opcionais puladas e zero falhas.
  A reexecução aprovou `LocalServiceTest.RoundTripAndLimits` em
  ambas as plataformas. Os logs são
  `ctest-local-service-fixture-followup-{windows,linux}.log`.

## Amostras, perfis de sonda e calibração em contagens ADC

- Os testes de lote nomeiam amostras por janela e por fase,
  taxas de amostragem, níveis de tensão, duração da lacuna e
  deslocamento temporal entre canais em nanossegundos. A fixture
  mantém explícitos os oito canais e as posições esperadas.
- A transformação física usa nomes distintos para volts por
  contagem do ADC, zero em contagens, atenuação e ganho do
  transdutor em amperes por volt. Os parâmetros de apresentação
  usam divisões, volts por divisão e segundos, conforme o campo.
- As entradas de disparo distinguem volts, amperes e pedidos
  acima ou abaixo da faixa. A fixture da EEPROM nomeia os índices
  24 e 56 do zero e do divisor da faixa de 20 V no CH1. Os valores
  de teste 1.980 e 505 ficam explícitos, assim como os códigos
  esperados de disparo. O perfil serializado nomeia zero, ganho
  e tara em amperes e confere a preservação dos bits de ganho e
  tara. O vetor de amostras ADC do reprocessamento permanece
  legível como fixture.
  [Tabela de calibração B5/B6](../reverse-engineering/usb-protocol.md)
- O LLVM 23.1.3 registrou 24 para 4 ocorrências em
  `sample_contract_test.cpp` e 24 para 10 em
  `probe_and_calibration_profiles_test.cpp`. Com os headers,
  foram 122 para 88 diagnósticos únicos, com 17 repetições em cada
  coleta. A reexpansão das 32 constantes confirmou 3.105 tokens
  equivalentes. Os 19 testes de amostras, sondas e protocolo de
  calibração passaram no Windows e no Linux via WSL2. As evidências
  estão em
  `samples-probes-fixture-review-{before,after}.log` e
  `samples-probes-fixture-token-comparison.log`, com os resultados
  em `ctest-samples-probes-fixture-review-{windows,linux}.log`.

## Respostas USB e fixtures de recuperação interrompida

- A resposta simulada E6 nomeia suas cinco leituras do ADC de
  temperatura. Os bytes de confirmação, os valores little-endian
  e o tamanho e conteúdo das respostas ARM válidas e malformadas
  permanecem explícitos para conferir o protocolo.
  [Temperatura e versão ARM](../reverse-engineering/usb-protocol.md)
- A gravação da recuperação usa 256 blocos de 256 KiB, a
  100 kSa/s, com carimbos espaçados por 700 ms. O cabeçalho
  legado cobre 60 bytes no CRC e tem 64 bytes antes do primeiro
  bloco. O poll observa o arquivo temporário a cada 5 ms até
  encontrar dados além desse cabeçalho. Os 64 bytes cortados da
  cauda do segmento danificado têm uma constante própria.
- O teste distingue os prazos do executável de recuperação e
  dos comandos de reconstrução e exportação do manifesto. A
  assinatura da lacuna terminal, os argumentos dos executáveis
  e os resultados esperados continuam visíveis na fixture.
- O LLVM 23.1.3 registrou 23 para 22 ocorrências em
  `usb_device_test.cpp` e 17 para 1 em
  `recovery_interruption_test.cpp`. Com os headers, foram
  147 para 130 diagnósticos únicos, com 17 repetições em cada
  coleta. A reexpansão das 13 constantes confirmou 5.101 tokens
  equivalentes. Os cinco testes direcionados passaram no Windows
  e no Linux via WSL2. As evidências estão em
  `usb-recovery-fixture-review-{before,after}.log` e
  `usb-recovery-fixture-token-comparison.log`, com os resultados
  em `ctest-usb-recovery-fixture-review-{windows,linux}.log`.
- A reexecução dos grupos headless `core` e `compression` no
  Linux via WSL2 aprovou 348 casos, com zero falhas e um caso
  pulado por falta de locale com vírgula decimal.
  O log é `ctest-usb-recovery-checkpoint-linux.log`.

## Ignição sintética, limites AMR e aplicação de presets

- A fixture de ignição nomeia a taxa de 100 kSa/s, a escala
  usada sem referência, o início e comprimento da rampa de
  disparo, a duração do burn e os parâmetros das oscilações
  amortecidas. As durações estão em amostras e os níveis em
  volts, mantendo as expressões e as posições no buffer.
- Os testes AMR distinguem o cabeçalho incompleto, a assinatura
  inválida e o arquivo que termina no primeiro par de calibração.
  Na serialização sintética, a contagem de amostras, os limites
  de calibração e os parâmetros das formas de onda estão nomeados.
  Os bytes de preenchimento e a sequência little-endian do
  cabeçalho inválido permanecem explícitos.
  [Formato AMR](../reverse-engineering/waveform-formats.md)
- Os testes Qt nomeiam tolerâncias para o nível de disparo, a
  escala de tensão por divisão e o offset. O teste de rejeição
  do preset define o estado inicial da base de tempo, do
  disparo e do canal ativo. As asserções do estado após a rejeição
  continuam com os resultados esperados explícitos.
- O LLVM 23.1.3 registrou 21 para zero ocorrências em
  `automotive_presets_test.cpp`, 12 para 2 em `amr_parser_test.cpp`
  e 9 para 2 em `preset_application_test.cpp`. Com os headers,
  foram 165 para 127 diagnósticos únicos, com 25 repetições em
  cada coleta. A reexpansão das 34 constantes confirmou 5.236
  tokens equivalentes. Os 23 testes selecionados passaram no
  Windows e no Linux via WSL2. As evidências estão em
  `automotive-amr-fixture-review-{before,after}.log`,
  `automotive-amr-fixture-token-comparison.log` e
  `ctest-automotive-amr-fixture-review-{windows,linux}-{core,qt}.log`.
  A execução em diretório sem as referências originais confirmou
  os mesmos 2.400 bytes do vetor de ignição sintética e 8.058
  bytes do AMR serializado antes e depois. O log é
  `automotive-amr-fixture-comparison.log`.

## Prazos e cargas da desconexão de assinantes e encerramento do daemon

- A fixture de assinantes distingue os prazos de abertura do processo,
  conexão do cliente e encerramento do daemon. As esperas depois da
  inscrição e da reinscrição são em milissegundos. Com a aquisição
  parada, os dois pedidos de prévia compartilham o prazo de 3 s e a
  espera de até 50 ms por tentativa. A máscara seleciona CH1 a CH4 e
  os 1.000 Hz são a taxa solicitada pelo cliente.
- A fixture de encerramento usa um prazo de estado de 6 s e um
  intervalo de consulta de 40 ms, expressos com `std::chrono`.
  Ela solicita 128 blocos do histórico, até 4.000 pontos por página
  e envia 96 pedidos consecutivos de prévia a partir do ID 1.000
  pela conexão que fica sem ler. A contagem esperada do histórico
  fica explícita.
- O teste Linux aplica o mesmo limite de 40.000 bytes nos campos
  soft e hard de `RLIMIT_FSIZE`. A verificação do tamanho do arquivo
  truncado mantém o valor esperado explícito. Os identificadores
  de canais rejeitados e os modos de permissão dos sockets também
  permanecem como referências diretas.
- O LLVM 23.1.3 registrou 12 para zero ocorrências em
  `service_peer_churn_test.cpp` e 8 para zero em
  `service_shutdown_test.cpp`. Com os headers, foram 49 para 29
  diagnósticos únicos, com 20 repetições em cada coleta. A reexpansão
  das 19 constantes confirmou 4.678 tokens equivalentes, incluindo
  o trecho compilado apenas no Linux. Passaram três testes no
  Windows e cinco no Linux via WSL2, onde também são exercitados
  o socket privado e o limite de tamanho do arquivo.
  As evidências estão em
  `service-lifecycle-fixture-review-{before,after}.log`
  e `service-lifecycle-fixture-token-comparison.log`, com os
  resultados em
  `ctest-service-lifecycle-fixture-review-{windows,linux}-{core,qt}.log`.

## Múltiplas instâncias e utilitários de teste

- A fixture de duas instâncias nomeia os tons Roll e Triggered, a
  tolerância relativa de 5%, os marcos de blocos gravados e os
  intervalos de consulta. Os valores de frequência esperados
  continuam explícitos. O teste do snapshot de calibração nomeia
  os zeros de 1.977 e 2.110 contagens e o disparo de 21 V que
  distingue os perfis.
- O wrapper do daemon reutiliza o prazo de conexão de 8 s do
  cliente RPC de teste. Os prazos de encerramento e de observação
  de estado continuam independentes. O cliente nomeia a cadência
  de reconexão e o buffer de leitura de 16 KiB. O executador de
  processos nomeia o prazo padrão de 15 s e reutiliza o buffer
  de 8 KiB para drenar a saída nos dois sistemas. O Windows
  aguarda até 5 s depois de forçar o encerramento do processo.
- O diretório temporário nomeia o máximo de 16 tentativas e deriva
  os 32 dígitos hexadecimais de duas palavras com 16 dígitos cada.
  O sandbox IPC distingue a largura hexadecimal dos sufixos de
  relógio e contador. As máscaras hexadecimais permanecem explícitas
  para mostrar os bits selecionados.
- O LLVM 23.1.3 registrou 12 para zero ocorrências no teste de
  múltiplas instâncias e 14 para 3 nos utilitários. A análise de
  três unidades, incluindo os demais headers, passou de 46 para
  23 diagnósticos únicos e de três para uma repetição. A reexpansão
  das 24 declarações confirmou 11.378 tokens equivalentes usando a
  cópia do worktree tirada antes desta etapa.
  As evidências estão em `multi-instance-fixture-review-{before,after}.log`
  e `multi-instance-fixture-token-comparison.log`.
- No Windows passaram 14 testes de integração e três de Qt Quick.
  No Linux via WSL2, os grupos `core` e `compression` tiveram 348
  aprovações, zero falhas e um caso pulado por falta de locale com
  vírgula decimal. Os resultados estão em
  `ctest-multi-instance-fixture-review-{windows,linux,quick}.log`.

## Renderização Widgets e edição concorrente de padrões

- O smoke test Widgets usa fontes de 9 pt quando disponíveis,
  janela de 1.200 × 750 px e cinco ciclos de eventos espaçados
  por 30 ms. A fixture ainda abre o AMR, aplica o preset, renderiza
  e confere as dimensões e a gravação da imagem.
- A fixture do editor usa oito posições para checar uma edição
  válida, o limite superior e a limpeza do padrão. Os leitores
  concorrentes percorrem o snapshot em passos de 97 posições
  enquanto o editor realiza 200 atualizações. Os bytes de máscara
  e o período esperado no upload continuam explícitos.
- Os 40 avisos nos três renderizadores correspondem a componentes
  RGB e de opacidade. A conferência no fonte associou cada literal
  a seu papel na paleta, incluindo grade, fundo, eixos, cursores
  e sinais especiais. Os componentes continuam junto das chamadas
  `QColor`. O inventário é `render-palette-reviewed-literals.tsv`.
- O LLVM 23.1.3 registrou 6 para zero ocorrências em
  `widgets_smoke_test.cpp` e 5 para 2 em `pattern_editor_test.cpp`.
  Com os headers, foram 45 para 36 diagnósticos únicos. A reexpansão
  das oito constantes confirmou 1.205 tokens equivalentes.
  Os quatro testes selecionados passaram no Windows e no Linux
  via WSL2. A leitura concorrente de snapshots passou em mais
  20 execuções em cada ambiente. As evidências estão em
  `widgets-pattern-fixture-review-{before,after}.log`,
  `widgets-pattern-fixture-token-comparison.log`,
  `ctest-widgets-pattern-fixture-review-{windows,linux}-{core,widgets}.log`
  e `ctest-pattern-snapshot-repeat-{windows,linux}.log`.

## Offsets do LSREC nas fixtures de argumentos e rotação

- A fixture da CLI nomeia os comprimentos dos cabeçalhos legado
  e de bloco. Os offsets de carimbo, tamanho do payload, flags,
  faixa e CRC explicitam o layout usado para construir arquivos
  legados, truncados ou com entradas de erro. Os offsets continuam
  definidos na fixture, de forma independente das estruturas do
  leitor. Os valores hexadecimais `0x0a` e `0x06` preservam
  explícitas as duas combinações de flags usadas na verificação.
  [Integridade do LSREC](lsrec-v2-integrity.md)
- A captura que verifica inversão nomeia as 16 amostras e
  mantém a contagem explícita passada à CLI. O teste de disputa
  por um arquivo usa o mesmo prazo para os dois processos. O
  perfil sintético identifica seu zero de 1.977 contagens,
  preservando os níveis de disparo fornecidos na linha de comando.
- Na rotação, o gerador de amostras nomeia o passo de fase,
  o passo ADC entre blocos e a quantidade de códigos ADC.
  Os cenários nomeiam a atenuação de 10×, o bloco de 100 pontos
  e as taxas dos testes de checkpoint e de reserva de disco.
- O LLVM 23.1.3 registrou 27 para 2 ocorrências em
  `acqd_arguments_test.cpp` e 9 para zero em
  `capture_rotation_test.cpp`. Com os headers, foram 82 para
  48 diagnósticos únicos, com 45 repetições por coleta.
  A reexpansão das 20 constantes confirmou 15.547 tokens
  equivalentes em relação ao worktree anterior a esta etapa.
  Cinco testes de rotação instrumentados registraram os mesmos
  154.348 bytes de entradas. Passaram 22 testes no Windows e
  21 no Linux via WSL2. O Windows inclui o caso de substituição
  de manifesto com um handle aberto. As evidências estão em
  `acqd-rotation-fixture-review-{before,after}.log`,
  `acqd-rotation-fixture-token-comparison.log` e
  `acqd-rotation-fixture-bytes-comparison.log`, com os resultados
  em `ctest-acqd-rotation-fixture-review-{windows,linux}.log`.

## Passo do CRC32, normalização FFT e tabelas nominais

- A construção das fatias CRC32 e o processamento dos bytes
  restantes reutilizam `LSREC_BITS_PER_BYTE`. A expressão
  desenrolada conserva os índices das fatias e as máscaras
  explícitas para mostrar a associação com cada byte de entrada.
  As asserções de representação e layout continuam verificando
  larguras fixas de forma independente dos tipos serializados.
- A FFT nomeia o peso de 0,5 aplicado à soma da janela na
  normalização dos bins internos do espectro unilateral. Os
  coeficientes e harmônicos das janelas, a fórmula de frequência
  de Nyquist e o cálculo de amplitude em DC e Nyquist continuam
  explícitos. [Corpus de FFT](../reverse-engineering/behavior-corpus.md)
- As tabelas de faixa e taxas agregadas em `core/types.hpp`
  apresentam cada valor nominal ao lado de seu código. O span
  de 5,118 V da faixa de 2,5 V permanece o valor nominal
  documentado. Os 60 literais remanescentes nos três arquivos
  foram conferidos no fonte e registrados em
  `crc-fft-rates-retained-literals.tsv`.
- O LLVM 23.1.3 registrou 27 para 25 ocorrências em
  `capture_format.hpp`; `fft_processor.cpp` manteve 20. A
  coleta das duas unidades passou de 92 para 90 diagnósticos
  únicos. Os 8.200 vetores de CRC testados coincidiram com uma
  implementação bit a bit em três pontos de divisão por vetor.
  A comparação antes e depois confirmou 98.400 bytes de resultados
  CRC e 464.983 bytes no verificador que inclui 288 casos de FFT.
  Os 57 testes selecionados de integridade, compressão e DSP
  passaram no Windows e no Linux via WSL2.
  As evidências estão em `crc-fft-contract-review-{before,after}.log`
  e `crc-fft-contract-comparison.log`, com os resultados em
  `ctest-crc-fft-contract-review-{windows,linux}.log`.

## Largura e máscara das palavras de aquisição USB

- `ADC_SAMPLE_WORD_BYTES` nomeia o tamanho de dois bytes da palavra
  little-endian de aquisição. Os decodificadores Triggered, Roll
  e Scan usam essa largura para validar tamanhos e navegar pelo
  buffer. O backend Triggered a reutiliza para calcular varreduras
  completas e preservar as palavras da cauda.
- `ADC_SAMPLE_WORD_MASK` seleciona os 12 bits da contagem ADC no
  desentrelaçamento e na cauda do Triggered. A checagem prévia dos
  bits altos no cenário de seis vias em taxa de pico permanece
  explícita. Os deslocamentos little-endian e as larguras da
  leitura de temperatura e da EEPROM têm seus próprios contextos.
  [Protocolo e capturas USB](../reverse-engineering/usb-protocol.md)
- O LLVM 23.1.3 registrou 55 para 52 ocorrências em
  `packets.hpp` e 6 para 5 em `usb_device.cpp`.
  Nas duas unidades, foram 151 para 147 diagnósticos únicos e
  76 para 73 emissões repetidas. A reexpansão no backend
  confirmou 11.014 tokens equivalentes, inclusive a conversão
  original para `unsigned` no tamanho mínimo da varredura.
- Os 175 casos de desentrelaçamento incluíram todas as 65.536
  palavras de 16 bits, entradas ímpares e máscaras esparsas.
  A comparação produziu 4.581.690 bytes de saída idênticos.
  Os 52 testes de protocolo, backend simulado e replay passaram
  no Windows e no Linux via WSL2.
  As evidências estão em `usb-adc-contract-review-{before,after}.log`,
  `usb-adc-contract-comparison.log` e
  `usb-adc-backend-token-comparison.log`, com os resultados em
  `ctest-usb-adc-contract-review-{windows,linux}.log`.

## Verificação acumulada após a revisão USB

- O verificador comparou a lista de unidades desta coleta com a
  linha de base e encontrou as mesmas 135, com zero faltas,
  excedentes ou erros de análise. As duas grafias do check
  identificaram as mesmas ocorrências. Nenhuma supressão para
  esses checks foi introduzida.
- A suíte headless `core` e `compression` no Linux via WSL2,
  com os binários reconstruídos depois da etapa USB, teve
  348 aprovações, zero falhas e um caso pulado por ausência de
  locale com vírgula decimal. O caso de locale passou no Windows
  junto com quatro testes de contrato RPC. Os logs são
  `ctest-usb-adc-checkpoint-linux-headless.log` e
  `ctest-usb-adc-checkpoint-windows-rpc-locale.log`.

## Falhas de escrita, histórico local e seleção de locale

- A interrupção de escrita no Windows distingue os buffers de
  pipe de 4 KiB e a leitura dos oito bytes da assinatura LSREC.
  O cenário de espera usa buffers de pipe e leitura de 64 KiB
  com responsabilidades próprias. No Linux, os limites de arquivo
  de 64 e 40.000 bytes representam, respectivamente, o cabeçalho
  sem blocos e um bloco parcial. O conteúdo esperado e os tamanhos
  verificados permanecem explícitos.
- O histórico local nomeia o período de 200 ms em que a captura
  parada deve conservar os blocos. As duas fases de processamento
  de eventos usam o mesmo intervalo de 10 ms. A seleção de locale
  nomeia seu buffer de 16 bytes e o valor 1,5, mantendo a string
  esperada e os valores JSON independentes.
- O LLVM 23.1.3 registrou 4 para zero ocorrências em
  `recording_io_failure_test.cpp`, 3 para zero em
  `recording_stall_test.cpp`, 3 para zero em
  `local_history_test.cpp` e 2 para zero em `json_locale_test.cpp`.
  Com os headers foram 127 para 115 diagnósticos únicos, com uma
  repetição em ambas as coletas. A reexpansão das 14 constantes
  confirmou 4.541 tokens equivalentes. Os seis testes
  executados em cada plataforma passaram. O Windows executou o
  teste com vírgula decimal, pulado no Linux via WSL2 por falta
  desse locale. As evidências estão em
  `io-history-locale-fixture-review-{before,after}.log` e
  `io-history-locale-fixture-token-comparison.log`, com os resultados
  em `ctest-io-history-locale-fixture-review-{windows,linux}-{core,qt}.log`.
- A reexecução da suíte de apresentação registrou 136 aprovações
  no Windows e 134 no Linux via WSL2, com dois testes AMR opcionais
  pulados no Linux e zero falhas em ambos os ambientes. Os logs são
  `ctest-io-history-locale-checkpoint-{windows,linux}-presentation.log`.
- No inventário anterior, duas ocorrências em `amr_validator.cpp`
  eram larguras de coluna e uma em `rpc/schema.hpp` era a máscara
  da metade baixa de um byte. O helper Qt recém-adicionado para
  calibração tem uma ocorrência que especifica 15 dígitos na
  passagem da tensão à CLI. Esses valores permanecem junto às
  chamadas que documentam o formato de saída.

## Conferência final

A coleta final com LLVM 23.1.3 confirmou as 135 unidades do inventário
inicial, com zero erros. As duas grafias do check apontaram o mesmo
conjunto de ocorrências. A queda foi de 3.017 diagnósticos únicos
(52,1%) e de 15.258 emissões repetidas em headers. Os diagnósticos
que permanecem continuam disponíveis no inventário deduplicado.

| Grupo | Referência preservada e verificação |
| --- | --- |
| USB e calibração | Os opcodes, bytes de replay, taxas medidas, divisores e a checagem de bits altos permanecem conferíveis no fonte e nas capturas. O comparador de desentrelaçamento cobre os 65.536 valores da palavra no barramento e o replay cobre os caminhos do backend. |
| LSREC, compressão e recuperação | As asserções de tamanhos permanecem independentes do código serializador. As comparações cobrem bytes de amostras, CRC incremental, contêineres e metadados reconstruídos. As verificações v1 a v5 exercitam gravações existentes e limites de truncamento. |
| RPC, aquisição, temporização e filas | Os formatos de mensagem, as opções padrão, os prazos e os limites de retenção têm comparações de representações, testes de serviço e testes de interrupção. Faixas, taxas e sessões sem relógio mantêm expectativas independentes nas fixtures. |
| DSP, análise automotiva e interface | Os coeficientes de janela, a escala e as unidades do corpus, as cores da paleta e os resultados esperados das medições continuam comparáveis diretamente. Há comparação de 288 casos de FFT, traços sintéticos, geometria e pixels, além dos testes de apresentação. |
| Benchmarks e testes | Os contadores esperados, máscaras, posições de edição, quantidades de linhas de exportação e valores das amostras continuam explícitos onde definem o cenário. No smoke Quick, a leitura por cenário distingue as pausas de toque dos limites de espera por mudança visual e dos tamanhos das fixtures. Os relatórios de benchmark foram comparados por carga e contadores. |

O inventário de contexto separa as ocorrências pelo trecho de código.
O arquivo `after-final-semantic-review-reviewed-assertions.tsv` localiza
201 literais de comparações e tolerâncias diretas. Os arquivos
`render-palette-reviewed-literals.tsv` e
`crc-fft-rates-retained-literals.tsv` registram decisões em grupos
de produção. As ambiguidades de engenharia reversa estão descritas
em **Literais mantidos e pendências**. A revisão introduziu zero
supressões para os dois checks.

Nos binários headless reconstruídos, passaram 345 testes no Windows
e 348 no Linux via WSL2. O caso de vírgula decimal ficou pulado
no Linux e passou no Windows. Os logs são
`ctest-final-semantic-review-{windows,linux}-headless.log`.
Na apresentação passaram 136 testes no Windows e 134 no Linux
via WSL2, com duas fixtures AMR opcionais puladas no Linux.
Os seis testes de renderização Widgets e Quick passaram no Windows
após reconstruir os alvos. As evidências são
`ctest-io-history-locale-checkpoint-{windows,linux}-presentation.log`
e `ctest-final-semantic-review-windows-render.log`.

## Reprodução

A configuração e a base de compilação são as da
[primeira rodada](clang-tidy-windows.md). Nesta máquina, o launcher
`py` apontava para uma instalação sem permissão de execução. O runner
oficial de LLVM 23.1.3 foi executado com `python` 3.12.10. O PowerShell
da sessão gravou a saída redirecionada em UTF-16, convertida para UTF-8
antes de chamar `.work/tidy/summarize.py`.

```powershell
$root = (Get-Location).Path
$llvm = 'C:/winlibsmingw64/bin'
$gcc = 'C:/Qt6/Tools/mingw1310_64'
$env:PATH = "$gcc/bin;C:/Qt6/6.7.0/mingw_64/bin;$llvm;$env:PATH"
$env:PYTHONIOENCODING = 'utf-8'
$filter = '(?i)^' + [regex]::Escape($root) +
    '[\\/](src|include|qml|ui|tools|tests|benchmarks)[\\/].*\.(c|cc|cpp|cxx)$'
python "$llvm/run-clang-tidy" -p build-tidy -j 5 `
    -clang-tidy-binary "$llvm/clang-tidy.exe" "-extra-arg=--sysroot=$gcc" `
    -use-color=false -source-filter $filter '-checks=-*,readability-magic-numbers'
```
