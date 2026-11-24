# Consolidação pós-review

Base local conferida: `c23a3f76d069d36a6673a1b226d8b828040d2269`. G40 está reaberta. A matriz abaixo é o estado inicial da revalidação. As referências da tabela G registram pistas históricas; cada teste precisa ser vinculado ao código e ao ambiente que realmente executou antes de avançar para `testado offline`, `integrado`, `validado fisicamente` ou `aceito`.

O relatório de review citado no plano ainda não foi localizado no checkout. Os achados abaixo são os transcritos no plano e têm reprodução ou inspeção indicadas por linha. A consulta ao run remoto por URL retornou 404. Os números de CTest, metas de FPS, duração de gravação e resultados de bancada da [auditoria anterior](../parity/final-parity-audit-report.md) permanecem referências históricas pendentes de reprodução e atribuição a logs.

## Achados R01–R11

| ID | Estado inicial | Evidência ou hipótese a conferir | Próximo teste |
| --- | --- | --- | --- |
| R01 | testado offline (índice e janela) | `8a5d3a0`, regressão raw16 com três faixas e máscara esparsa | C03, leitura sequencial, exportação e metadados de perfil |
| R02 | testado offline (janela e CSV) | `a3cf41b`, timestamp em três blocos, duas lacunas, mudança de taxa e máscara | C04, domínios de relógio, duração de lacuna, cursores/DSP e visualização |
| R03 | testado offline (payload e metadados V3) | `00b7e32`, CRC de bloco V3, leitura V1/V2 e migração | C05, codificação explícita dos campos, consistência do trailer e testes de limites |
| R04 | testado offline na CLI e no daemon, configuração disponível na GUI | Captura simulada com rotação e verificação por segmento, com início e parada também pelo controlador Qt | C07, validar rotação multissegmento pela GUI, interrupção e aquisição física |
| R05 | testado offline (recuperação exclusiva) | `fcc2864`, aliases, destino existente, concorrência e lacuna terminal | C07/C08, publicação temporária, falhas de I/O e validação integrada da fila |
| R06 | não iniciado | Origem dos dados de análise no serviço | C10, comparar dados integrais com preview reduzido |
| R07 | não iniciado | Distribuição de dados e isolamento de consumidores | C10, teste de serviço com redução visual e gravação simultânea |
| R08 | não iniciado | Presets, Single e estado aplicado | C12, aplicar preset simulado e verificar falha parcial |
| R09 | não iniciado | Metrologia e integração funcional | C11/C13, verificar ações reais e resposta a gaps |
| R10 | não iniciado | Integração de análise, sessões e formatos | C11/C13, round-trip pelo produto e revisão de metadados |
| R11 | reproduzido | Windows reconhece `0783:5725` como HANTEK1008 e informa serviço `DSO6CDE` via `DEVPKEY_Device_Service` | C15/C16, comparar diagnóstico do aplicativo com PnP e testar associação WinUSB autorizada |

### Revalidação dos achados de análise e sessões

| Achado | Evidência atual | Aceite pendente |
| --- | --- | --- |
| R06/R07 | `TestLocalService` exercita aquisição Roll simulada e mantém o preview em 512 pontos enquanto a análise recebe 4.000 amostras. A janela de quatro blocos coincide byte a byte com o histórico em ordem. FFT de 1 kHz fica dentro de um bin tanto no cliente do daemon quanto no replay LSREC. | Medir o isolamento dos consumidores sob carga e validar as fronteiras da análise segmentada nos cenários restantes do plano. |
| R08 | `TestLocalService` em `61e21cb`, Windows Qt e daemon simulado. O controlador só confirma o preset após o daemon responder com máscara e taxa esperadas. Rejeição durante aquisição preserva o preset confirmado. Com um servidor de teste silencioso, o timeout abandona o preset e a ação de início enfileirada. Dois armamentos Single, um via IPC e outro pelo controlador, geram arquivos distintos com um bloco íntegro e trailer. A transição para Roll limpa Single e produz pelo menos quatro blocos. | Confirmar configuração e gatilho em bancada USB e revisar a cobertura automotiva com sinais reais. |
| R09 | Windows Qt em `12917ea`. `TestTwentyMeasurements`, `TestFftIntegration`, `TestMathChannels`, `TestXyPlot` e `TestReferenceTrace` passaram. O teste QML alimenta amostras sintéticas e verifica as duas linhas exatas do CSV recortado. Um recorte vazio mantém o diálogo aberto e preserva o destino byte a byte. | Exercitar as ações de análise restantes pela interface, comparar sinais de bancada com referência metrológica e verificar a UX de indisponibilidade. |
| R10 | Windows Qt em `12917ea`. `TestSessionDocument` restaura em processo novo a configuração e a referência a 2 kHz, com lacuna, metadados de calibração e gerador desligado. O smoke QML salva, restaura a escala original e rejeita JSON corrompido preservando o estado. Os caminhos usam Unicode e caracteres reservados. | Validar o seletor nativo e Linux Qt, além da interoperabilidade legada que ainda carece de amostras verificadas. |
| R11 | Windows x64 em `12917ea`. O Hantek com driver `DSO6CDE` foi enumerado e a tentativa ativa retornou `LIBUSB_ERROR_NOT_SUPPORTED`, com diagnóstico específico. | Confirmar troca real para WinUSB, acesso ativo e retorno ao driver original. |

## Tarefas anteriores

| ID | Critério | Estado inicial | Referência histórica | Revalidação |
| --- | --- | --- | --- | --- |
| **G01** | Reconciliar o checkout e a validação | reproduzido | 18/18 testes CTest passando; baseline validado em `0f7873b` | C01 |
| **G02** | Inventariar aplicativo original e escopo de paridade | implementado | `docs/parity/feature-matrix.md` gerado; manifesto SHA-256 em `binary-inventory.md` | C02 |
| **G03** | Revalidar referências e procedência | não iniciado | `compatibility-matrix.md` revalidado com SHAs fixos e comparativo detalhado | C02/C17 |
| **G04** | Fluxo reproduzível no Ghidra | não iniciado | Scripts em `tools/reverse_engineering/ghidra/`, exportação verificada | C17 |
| **G05** | Corpus de comportamento e comparação diferencial | implementado | Suíte `TestBehaviorCorpus`, geradores e `behavior-corpus.md` | C17 |
| **G06** | Especificar formatos legados e configurações | implementado | AMR, RFC, DFR, SQU, SET | C13/C17 |
| **G07** | Dúvidas de protocolo e calibração | implementado | EEPROM (B5/B6, F7/F8/FA), comandos E4..E9, fórmulas em `calibration.hpp` | C17/C18 |
| **G08** | Protocolo, memória e clock do gerador | implementado | B7, B8, B9, BB, BC, BF, BA, EA; `digital_pattern.hpp`; `generator.md` | C17/C18 |
| **G09** | Unificar amostras, unidades, tempo e validade | implementado | `SampleBatch`, `ChannelTransform`, `TimeQuality`, `PhysicalUnit`, `unified-sample-contract.md` | C03–C06 |
| **G10** | Corrigir cálculos que comprometem análises | implementado | PreMeas corrigido, ignição desacoplada de V/div, `measurements-precision.md` | C10/C11/C17 |
| **G11** | Janela inteira e eventos curtos no preview | implementado | Decimação min/max cronológica em `include/hantek/dsp/decimation.hpp`, `Preview` e SceneGraph; `TestPreviewEnvelope` | C06/C10 |
| **G12** | Estados de aquisição, Single e gravação | implementado | Máquina de estados `Preview::State`, modo Single com parada limpa, `--no-record`, `TestAcquisitionStateMachine` (25/25 CTest) | C12/C18 |
| **G13** | Calibração, pontas e transdutores | implementado | `probe_profile.hpp`, `CalibrationProfile`, inversão e trigger, CLI `--probe`/`--invert`, `TestProbeAndCalibrationProfiles` (26/26 CTest) | C03/C12/C18 |
| **G14** | Evoluir LSREC com integridade | implementado | Trailer de 64B (`LSEND01`), 4 estados de integridade, `audit_integrity`, `recover_capture`, `TestLsrecIntegrity` (27/27 CTest) | C05/C07 |
| **G15** | Controle de filas, perdas e custo | reproduzido | Buffer bounded, 3 políticas de overflow, abort determinístico (< 100 ms), desacoplamento Preview/UI, `TestRecordingQueueControl` (28/28 CTest) | C06–C08 |
| **G16** | Rotação, manifesto e orçamento de disco | implementado | `RotatingCaptureWriter`, rotação por tamanho/tempo, `session_manifest.json`, parada limpa < 100 MB (`ClosureReason::DiskSpaceLow`), `TestCaptureRotation` (29/29 CTest) | C07 |
| **G17** | Durabilidade, recuperação e falhas de I/O | implementado | `librescope_recovery`, persistência pós-flush (crash), harness de 11 falhas, relatório quantitativo, `TestCaptureDurabilityAndFaults` (30/30 CTest) | C05/C08 |
| **G18** | Replay por janela, índice e cache | implementado | `IndexedCaptureReader`, LRU cache < 32MB, seek $O(\log N)$ (0.022 µs), overview zero-load, multi-segment nav, `TestIndexedCaptureReplay` (31/31 CTest) | C03–C05/C09 |
| **G19** | Exportação por streaming (CSV, AMR, texto) | implementado | `StreamingExporter`, `librescope_export`, CSV RFC 4180, TSV Scope.exe, AMR round-trip, `TestStreamingExport` (32/32 CTest) | C03–C05/C09 |
| **G20** | 20 medidas automáticas do osciloscópio | implementado | 20 medidas IEEE 181 (12 nível, 8 temporais), histograma modal, Vcrms síncrono, `TestTwentyMeasurements` (33/33 CTest) | C10/C11 |
| **G21** | Integração de FFT na aplicação | implementado | `docs/architecture/fft-integration.md`, `TestFftIntegration` (34/34 CTest) | C10/C11 |
| **G22** | Canais matemáticos (+, -, *, /, inv) | implementado | `docs/architecture/math-channels.md`, `TestMathChannels` (35/35 CTest) | C10/C11 |
| **G23** | Modo X-Y com preservação de fase | implementado | `docs/architecture/xy-mode.md`, `TestXyPlot` (36/36 CTest) | C11 |
| **G24** | Cursores (Cruzado, Rastreio, H, V) | implementado | `docs/architecture/cursor-system.md`, `TestCursorSystem` (37/37 CTest) | C04/C11 |
| **G25** | Referências independentes e RFC | implementado | `docs/architecture/reference-trace-rfc.md`, `TestReferenceTrace` (38/38 CTest) | C11/C13 |
| **G26** | Presets automotivos aplicam configuração real | implementado | `docs/architecture/automotive-presets.md`, `TestPresetApplication` (39/39 CTest) | C12 |
| **G27** | Catálogo automotivo e ajuda por procedimento | implementado | `docs/architecture/automotive-catalog-guide.md`, `TestAutomotiveCatalog` (40/40 CTest) | C12/C14 |
| **G28** | Análise de ignição e sinais reais no replay | implementado | `docs/architecture/automotive-analysis-pipeline.md`, `TestAutomotiveAnalyzer` (41/41 CTest) | C10/C12 |
| **G29** | Modelo de padrão e editor digital | implementado | `docs/architecture/digital-pattern-generator.md`, `TestDigitalPattern` (42/42 CTest) | C14/C18 |
| **G30** | Gerador no backend USB e serviço | implementado | `docs/architecture/generator-backend-and-service.md`, `TestGeneratorBackend` (43/43 CTest) | C17/C18 |
| **G31** | Medição física e comprovação de reprodução | não iniciado | `docs/architecture/generator-physical-bench-and-local-replay.md`, `hantek_cli` bench | C18 |
| **G32** | Salvar/restaurar sessões e preferências | implementado | `docs/architecture/session-persistence-and-migration.md`, `TestSessionDocument` (44/44 CTest) | C13 |
| **G33** | Exportar imagens, impressão e relatórios | implementado | `docs/architecture/reporting-and-export.md`, `TestReportGenerator` (45/45 CTest) | C13 |
| **G34** | Consolidação da UI Desktop e Touch (Qt Quick) | implementado | `docs/architecture/consolidated-instrument-ui.md`, `test_quick_smoke` (16 screenshots) | C14 |
| **G35** | Idiomas (pt_BR, en_US), contraste e estilo | implementado | `docs/architecture/i18n-accessibility-and-themes.md`, `test_quick_smoke` (18 passos) | C14 |
| **G36** | Medição de desempenho baseline e profiling | implementado | `docs/architecture/performance-baseline-and-profiling.md`, `docs/benchmarks/baseline_report.json`, `TestBenchmarkPipeline` | C19 |
| **G37** | Otimização de gargalos medidos | implementado | `docs/architecture/measured-performance-optimizations.md`, `TestBenchmarkPipeline` (46/46 CTest) | C19 |
| **G38** | Portabilidade USB (Linux, Windows, Raspberry Pi) | implementado | `docs/setup/portable-installation-and-usb-guide.md`, `librescope_doctor`, `TestPortableDiagnostics` (47/47 CTest) | C15/C16/C20 |
| **G39** | Empacotamento, CI e documentação | implementado | Pacotes instaladores e docs finais | C01/C16/C20 |
| **G40** | Auditoria de paridade e revisão end-to-end | não iniciado | Testes de aceitação integrados 1..16 | C21 |

## C01 — Baseline Windows

Commit `9034c47`, Windows x64 em VM AMD EPYC-Milan, GCC MinGW 13.1, libusb 1.0.30. Builds Ninja novos em `.work/c01-win64-headless` (Debug) e `.work/c01-win64-gui` (Release, Qt 6.7.0). CTest invocado de `$env:TEMP` com `-j 4 --output-on-failure`.

- Antes da correção, o executável da fila reportou 7/8 a partir de `$env:TEMP`, com falha de abertura da captura. O build novo também reproduziu erro de link em `TestAcquisitionStateMachine` por falta de `service::serve`.
- Headless compilou e passou 27/27 testes. Este total local inclui o replay opcional do fornecedor, presente nesta máquina.
- GUI compilou e passou 44/47, incluindo os smokes Qt Quick e o software renderer. Asserções antes suprimidas por `NDEBUG` revelaram falhas em `TestAutomotiveCatalog` (busca por “ignição”), `TestAutomotiveAnalyzer` (oscilações de bobina) e `TestDigitalPattern` (contagem na fronteira da volta CKP 60-2).
- C01 permanece aberto. Logs locais `.work/c01-win64-{headless,gui}-ctest.log` e os logs correspondentes de build. Próximo teste é corrigir as três falhas e repetir em checkout limpo. Linux, Qt 6.4 e CI remoto seguem pendentes. WSL não tem distribuição instalada nesta VM.

## C15 — Associação atual

Rechecagem em `b443b5a`, Windows x64. O dispositivo segue presente com status PnP OK e serviço `DSO6CDE`. `librescope_doctor --claim --json` enumerou o dispositivo e leu seus descritores. Encerrou com código 1 e uma falha em `USB Driver Configuration`, com código libusb `-12` (`NOT_SUPPORTED`). A abertura não alcançou o claim. A associação foi apenas consultada. Evidência local em `.work/dsp-current-usb.json`. O experimento de bancada pendente é repetir o claim e a leitura do sinal de calibração com associação WinUSB confirmada pelo PnP.

`Get-PnpDevice` encontrou `USB\VID_0783&PID_5725\6&78514C6&0&18` com status OK. `Get-PnpDeviceProperty -KeyName DEVPKEY_Device_Service` informou `DSO6CDE`. `librescope_doctor --json` inicializou libusb e enumerou o Hantek, mas `libusb_open` retornou `LIBUSB_ERROR_NOT_SUPPORTED`. O processo retornou zero com warning apesar de o transporte estar indisponível. A associação permaneceu intacta durante o diagnóstico. O fluxo de troca e os estágios de abertura, claim e protocolo permanecem pendentes.

## C19 — Ensaio preliminar de referência

Execução única do binário preexistente `build_qt6_official/benchmark_pipeline.exe`, em diretório isolado, com logs em `.work/c19-legacy-benchmark`. A origem exata do binário ainda não foi comprovada e o programa antigo grava metadados de ambiente e data fixos. Resultados servem para preparação do ensaio: P95 de 475,6 µs para busca e janela do índice, 3,805 ms para 20 medidas em oito canais de 100 mil amostras e 633,5 µs para decimação de geometria. A execução não mede USB físico, FPS, durabilidade nem oito horas de gravação. C19 continua aberto.

## C01, C02 e C03 — Seguimento

- Qt Release, 47/47 em `de0f40a`, execução paralela a partir de `$env:TEMP`, log `.work/c01-win64-gui-final-ctest.log`. O caso de AMR proprietário passou a ser executado mediante diretório explícito, com asserções preservadas. A variante de injetor falhou com o arquivo local; investigar escala, taxa e polaridade em C12/C17 antes de atribuir a falha ao algoritmo ou à captura.
- As quatro referências de upstream foram corrigidas a partir de `git ls-remote` das branches documentadas. Isso verifica os hashes das referências, sem revalidar as inferências de protocolo.
- C03 reproduziu o erro de amplitude no novo teste antes da correção. Em `8a5d3a0`, `TestIndexedCaptureReplay` verifica índice e janela para ADC 2548 em CH1/CH3/CH6 com 400 mV, 2,5 V e 20 V. CTest headless 27/27, log `.work/c03-win64-headless-ctest.log`. O replay indexado usa o ganho nominal da faixa gravada; para raw16 sem faixa, preserva a interpretação histórica de 20 V. A indicação pública dessa limitação, os metadados históricos de calibração e o contrato compartilhado seguem pendentes.

- Checkout limpo e separado em `8a5d3a0`, Qt 6.7 Release, 46/46 em 17,95 s. O build usou o SDK externo libusb e o submódulo GoogleTest. CTest foi lançado de `$env:TEMP`. O replay opcional do fornecedor não foi registrado nesse checkout, sem afetar os testes obrigatórios. Log `.work/c01-clean-ctest.log`.
- Em `0316ca7`, o leitor sequencial preserva raw16 e associa a mesma transformação nominal usada pelo índice, pela janela e pela GUI de replay. A regressão verifica também o CSV da máscara esparsa. Validação Windows com 27/27 headless e 47/47 GUI para a mudança de produção, mais a regressão CSV dirigida em headless. Logs `.work/c03-shared-{headless,gui}-ctest.log`. C03 segue aberto para procedência por bloco, calibração, ponta e metadados de janelas que atravessam configurações distintas.
- A instância Windows usa `oem30.inf`, fornecedor Hantek, versão 3.4.7.0 e código de problema PnP 0. C15 deve distinguir associação válida no PnP de transporte indisponível para libusb.

## C04 e C05 — Replay e exportação

- `a3cf41b`: regressão reproduziu duas lacunas omitidas no CSV. O teste começa dentro de um bloco, cruza dois limites de bloco e um limite de lote de 256 amostras, e compara os timestamps com nove dígitos, inclusive para um valor acima do alcance inteiro exato de double. O caso multissegmento verifica taxas de 1 e 2 kSa/s, canais ausentes em cada segmento e rejeição por TSV/AMR. Windows headless 27/27 e Qt 6.7 Release 47/47, logs `.work/c04-ctest.log` e `.work/c04-gui-ctest.log`. C04 segue aberto para qualidade e domínio do relógio, duração de lacunas, estados de trigger e integração com análise e visualização.
- `7e63d72`: flip de um byte de payload reproduziu divergência entre leitores. A abertura indexada e uma releitura em cache miss descartam o bloco alterado. O teste preserva o prefixo íntegro de arquivo com `LSGAP01` e rejeita dados anexados após o trailer. Windows headless 27/27 e Qt 6.7 Release 47/47, logs `.work/c05-ctest.log` e `.work/c05-gui-ctest.log`. LSREC v1/v2 ainda usam CRC do payload. Um campo de cabeçalho de bloco alterado plausivelmente antes de indexar continua fora da cobertura desse CRC. C05 e a recuperação indexada do C09 seguem abertos.

- Em `9b8ce4e`, o índice calcula envelopes diretamente no payload validado. Em cinco rodadas alternadas por variante, no mesmo LSREC sintético de um bloco de 48 MiB e MinGW Release, a mediana da abertura foi 37,3 ms antes da validação compartilhada, 137,7 ms com duas cópias e 123,2 ms com um buffer. O pico mediano do working set foi 51,8 MiB, 99,8 MiB e 51,8 MiB. Todas as variantes encontraram 3.145.728 amostras por canal. O custo temporal restante inclui a validação do payload. Teste local em `.work/c05-index-probe.csv`. CTest headless 27/27 e Qt Release 47/47 nos logs `.work/c05-single-buffer-*-ctest.log`.

## C05 — CRC de metadados no formato V3

`00b7e32` passou a gravar LSREC V3 com CRC IEEE sobre os 32 primeiros bytes do cabeçalho de bloco e o payload. Os testes alteram timestamp plausível, sequência e flags sem alterar o payload, verificam a regra legada V2 e recuperam V1 com rótulo raw contendo floats. A migração com a CLI de um bloco raw16 V2 de 48 MiB produziu V3 com 3.145.728 amostras por canal e SHA-256 da origem inalterado. CTest Windows headless 27/27 e Qt 6.7 Release 47/47 nessa rodada. O teste dirigido de recuperação V1 também passou em headless. C05 segue aberto para codificação canônica explícita e auditoria consistente da conclusão entre leitores.

## C08 — Destino exclusivo de recuperação

`fcc2864` usa identidade física e criação exclusiva do destino. O teste confronta caminhos equivalentes, hardlink e symlink quando suportados, destino existente e dois recuperadores concorrentes. Verifica bytes da origem, contagem no CH3 e marcador terminal no destino. Os casos de bloco final truncado e trailer corrompido passam a exigir diagnóstico terminal e confirmar a contagem do prefixo válido. Windows headless 27/27, log `.work/c08-recovery-ctest.log`. Em caso de falha de escrita, a saída exclusiva pode ficar como arquivo parcial. Publicação via arquivo temporário e verificação integrada das políticas de fila permanecem abertas.

## C05 e C09 — Validação do encerramento e publicação da exportação

- `7e7f1e1` moveu para o decodificador compartilhado a conferência das contagens e do fim físico do arquivo após o trailer. O teste verifica que um trailer com CRC válido e contagem errada falha nos leitores sequencial e indexado. Bytes após um trailer válido também falham, inclusive na auditoria sequencial. Windows headless 27/27, log `.work/c05-trailer-ctest.log`.
- `a311871` grava CSV, TSV e AMR em área temporária ao lado do destino e publica sem substituir arquivos. O teste reproduziu uma sobrescrita antes da correção e depois confirmou a preservação de destino existente, alias da origem e arquivo criado durante a exportação. Windows headless 27/27 e Qt 6.7 Release 47/47, logs `.work/c09-export-ctest.log` e `.work/c09-export-gui-ctest.log`. A publicação POSIX com link físico ainda precisa de teste nativo. A recuperação LSREC ainda grava diretamente em um destino exclusivo.

- Em `f66ef15`, a recuperação passou a usar a mesma publicação exclusiva do exportador. O arquivo final só é publicado após fechamento bem-sucedido e quando há blocos recuperados. Teste com captura sem amostras confirma ausência de destino e limpeza da área temporária. Os testes de destino existente, aliases e recuperações concorrentes continuam ativos. Windows headless 27/27 e Qt 6.7 Release 47/47, logs `.work/c08-staging-ctest.log` e `.work/c08-staging-gui-ctest.log`. A publicação em Linux e a simulação de interrupção do próprio processo recuperador entre gravação e publicação continuam pendentes.

- O teste de integração `TestRecoveryInterruption` encerra o processo real após observar escrita de payload na área temporária. Confirma que o destino permanece ausente, que o SHA-256 da origem fica intacto e que uma nova recuperação publica e verifica os 256 blocos. A área da tentativa interrompida pode permanecer. Windows headless 28/28, com três repetições consecutivas do teste dirigido, logs `.work/c08-interruption-{repeat,ctest}.log`. A execução nativa em Linux ainda está pendente.

- A busca indexada por timestamp usa uma ordem auxiliar apenas quando os timestamps regridem. A ordem lógica por amostra permanece a do arquivo. O CSV agora marca a retomada após um marcador terminal em um segmento anterior, inclusive se a sequência numérica continuar. A regressão multissegmento combina relógio regressivo, mudança de taxa e máscara e retomada após perda. No Windows, CTest headless 28/28 e teste dirigido do novo cenário aprovado.

- O Qt Quick testou a navegação tátil entre dois blocos separados por lacuna. Cada lado usa sua própria janela para matemática e FFT, com frequências de 62,5 e 125 Hz na fixture. O controlador invalida o resultado espectral anterior ao trocar de bloco e descarta resultados assíncronos superados. Windows Qt 6.7 Release 48/48, incluindo os smokes normal e software, log `.work/c04-analysis-ctest.log`. Seleção visual contínua de múltiplos spans e integração das lacunas no DSP do serviço continuam abertas.

## C09 — Exportação de sessões movidas e recuperadas

- Windows x64, Qt 6.7 e MinGW 13.1 Release, revisão `2a692dc`. Build completo e 53/53 testes offscreen em 78,57 s. Inclui recuperação com CRC inválido, retomada após pressão na fila, manifesto com caminho relativo, exportação das lacunas e os dois smokes Qt Quick. Na sessão recuperada de um bloco, a interface mostra perdas no início e no fim e mantém as 256 amostras verificadas. Log em `.work/recovery-full-ctest.log`.

- `librescope_recovery --rebuild-manifest --skip-damaged` gera um manifesto separado com os segmentos verificáveis e um inventário dos omitidos. No Windows, três execuções consecutivas de `TestRecoveryInterruption` confirmaram CRC inválido no segmento intermediário, hash do segmento danificado preservado, retomada marcada no CSV, lacuna terminal, lacuna na primeira amostra quando só o último segmento sobrevive e falha explícita sem JSON quando nenhum segmento é utilizável.

- Windows x64, Qt 6.7 e MinGW 13.1 Release, revisão `6791104`. Build completo e 53/53 testes offscreen em 81,09 s. A suíte inclui exportação com lacunas nas fronteiras, metadados de posição da seleção e os cenários de interrupção e retomada em pipe. Um ensaio manual com os binários de produção exportou três amostras de dois canais a partir do índice 128 e verificou o cabeçalho e os tempos relativos 0, 5 e 10 µs. O exemplo da [documentação do exportador](../architecture/streaming-export.md) usa os dados dessa execução simulada. Log da suíte em `.work/export-full-ctest.log`.

- O CSV contabiliza uma lacuna terminal no fim da seleção, sem contar de novo uma fronteira interna já representada pelo próximo bloco. AMR e TSV legado rejeitam seleções que incluem a lacuna terminal e a CLI indica CSV. O teste abre uma captura de 12 amostras com lacuna no fim, verifica o metadado e a contagem no CSV, exige ausência de destino legado após rejeição e confirma a exportação legada das 11 primeiras amostras. Windows passou em `TestStreamingExport`, `TestRecoveryInterruption` e `TestWindowsInstalledHeadless`.

- Windows x64 com Qt 6.7 e MinGW 13.1, revisão `a03d68b`. A suíte completa em offscreen passou em 52/52 testes em 77,45 s, com uma VM Linux instrumentada compilando em paralelo. `TestStreamingExport` verifica fronteiras de tempo entre segmentos com taxas diferentes. Os dois smokes Qt Quick verificam o toque em “Ir ao tempo”, a rejeição de um valor fora da sessão e a navegação com vírgula decimal. O teste de recorte por cursores pausa o simulador para preservar o bloco de referência e passou em cinco repetições consecutivas do smoke software antes da suíte completa. Log local em `.work/qt-current-test.log`. Esses ensaios usam replay e simulador, com toque sintetizado pela suíte Qt.

- Na CLI, um manifesto em UTF-8 abre segmentos ao lado do JSON e aceita um destino CSV Unicode. O TestRecoveryInterruption exporta uma janela com CH1 e CH8 atravessando a lacuna de um segmento removido, compara a coluna de lacuna com os índices esperados e verifica que uma cópia em outra pasta usa os arquivos locais.
- Ao indexar um manifesto com tamanho e CRC32, o leitor rejeita segmentos truncados e substituições pelo conteúdo de outro segmento do mesmo tamanho. O CRC integral é calculado durante a leitura usada para indexar. Os 49 testes do Windows Qt 6.7 Release passaram em `82059d9`, incluindo TestRecoveryInterruption, TestStreamingExport e TestIndexedCaptureReplay. Log `.work/c09-full-ctest.log`. O ensaio de janela é curto. Latência em sessão grande, uso de memória e navegação multissegmento pela GUI continuam pendentes.
- Medição sintética Windows MinGW Release em `4ecee09`, oito segmentos, 256 MiB e cache LRU limitado a 4 MiB. A abertura com verificação dos CRCs levou 279 ms logo após gravar os arquivos. Para janelas de 512 amostras, 512 consultas pseudoaleatórias tiveram p50/p95 de 0,550/0,978 ms e 512 consultas repetidas de uma janela sobre uma fronteira tiveram 0,014/0,021 ms. O cache contabilizou 3,76 MiB, sem medir RSS. Exportar um milhão de amostras de CH1 e CH8 através de uma fronteira levou 1,84 s e produziu 30,5 MB de CSV. Fonte e log locais em `.work/c09-index-probe.cpp` e `.work/c09-index-probe.log`. Esta rodada não mediu cache frio do sistema operacional nem usou USB.

- No Qt Quick, a abertura de manifesto ocorre em segundo plano. O teste abre dois segmentos, cruza uma lacuna, retorna por toque ao primeiro bloco e exporta 512 amostras. Verifica linha a linha a tensão de cada segmento e que só a primeira linha do segundo tem a marca de lacuna. Ambos os smokes e TestRecoveryInterruption passaram no Windows, log `.work/c09-qt-session-csv-ctest.log`. Latência de abertura e RSS da GUI em sessões grandes permanecem pendentes.

- O modo `test_quick_smoke --benchmark-replay <manifesto>` mede abertura até a entrega do primeiro bloco e saltos pseudoaleatórios no controlador com QML carregado. Cinco processos Windows Qt 6.7 Release em offscreen/software abriram oito segmentos sintéticos (256 MiB, 1.024 blocos), com mediana de 306 ms até o primeiro bloco. Em 128 saltos por processo, as medianas de p50/p95 por rodada foram 12,7/23,5 ms, incluindo a espera do loop Qt Test. Os picos de working set ficaram entre 96,1 e 96,6 MiB, amostrados pelo processo externo. A medição não força cache frio do sistema operacional, nem mede o tempo de apresentação em monitor físico. Fonte da fixture e logs em `.work/c09-gui-fixture.cpp` e `.work/c09-gui-bench-*.log`.

## C10 — Janela de análise via IPC

- Windows x64 Qt 6.7/MinGW 13.1 Release, revisão `317304f`. Build completo e 53/53 testes offscreen em 26,98 s com três testes em paralelo. O teste de serviço reconecta a GUI a uma captura Roll concluída, confirma a presença de amostras, reinicia a aquisição e verifica que o sinal de início já observa a forma de onda limpa e uma nova geração. Os dados são simulados. Logs em `.work/generation-full-build.log` e `.work/generation-full-ctest.log`.

- Windows x64 Qt 6.7/MinGW 13.1 Release, revisão `0c91ae7`. Build completo e 53/53 testes offscreen em 26,63 s com três testes em paralelo. O serviço em Roll simulado entregou 4.000 amostras idênticas bit a bit às do histórico e do LSREC, com preview de 512 pontos e metadados temporais do primeiro bloco. Os smokes validaram a transição para relógio desconhecido em FFT, MATH, X–Y, cursores de canal e REF, diagnóstico automotivo e recorte de relatórios. A exportação integral sem relógio usa índice amostral. Logs em `.work/timing-full-build.log` e `.work/timing-full-ctest.log`. A suíte headless Linux instrumentada da mesma revisão foi iniciada em QEMU.

- TestLocalService solicitou pelo IPC real quatro previews separados por 180 ms, com amostras de análise, medições e coordenadas. O simulador gravou mais blocos que o número de consultas durante o intervalo, sem descartes ou lacunas de sequência. O teste também verifica o trailer e os contadores finais. Windows, aquisição simulada.

- O Qt e a CLI de serviço mantêm o preview de 512 pontos com as coordenadas de origem separadas das amostras de análise. No Roll sintético, até quatro blocos contíguos compõem uma janela de 4.000 amostras. TestLocalService no Windows confirmou que o payload combinado é idêntico, byte a byte, ao histórico concatenado em sequência. A FFT localizou a senoide de 1 kHz dentro de um bin em três caminhos: simulação direta, daemon por IPC real e replay Qt da gravação produzida pelo daemon. Logs `.work/c10-tone-replay-ctest.log` e `.work/c10-tone-ctest.log`. A aquisição física continua pendente.

O protocolo IPC passou a entregar uma janela uniforme em float32 little-endian Base64 mediante solicitação. O cliente Qt mantém o envelope de até 512 pontos separado dos dados de análise. O teste com o daemon simulado verifica FFT de CH2 a 100 Hz dentro de um bin, matemática com mais de 512 amostras, preview limitado e invalidação ao trocar de modo. Windows headless 28/28 e Qt 6.7 Release 48/48, logs `.work/c10-headless-ctest.log` e `.work/c10-service-ctest.log`. C10 segue aberto para histórico multibloco e análise segmentada, coordenadas do envelope, diagnóstico automotivo automático no serviço e validação de desempenho de ponta a ponta.

- A análise automotiva automática do cliente Qt passou a funcionar com a janela uniforme IPC. O despacho usa os IDs reais do catálogo e é compartilhado pelo modo local e pelo replay, inclusive na troca de lado de uma lacuna. O teste IPC confirmou a análise secundária do CH2 ao selecionar `PROC_IGN_PRI_SEC` durante uma aquisição simulada. Qt 6.7 Release no Windows 48/48, log `.work/c12-auto-ctest.log`. O cenário comprova a seleção de sinal e a execução automática. Correlação primário/secundário, diagnósticos com sinais reais, confirmação de presets no daemon e os demais critérios de C12 seguem abertos.

- O Qt envia os presets de serviço como configuração IPC e só confirma o nome e o procedimento associado após o retorno correspondente do daemon. O teste simulado confirma mudança da máscara, rejeição durante aquisição, preservação do preset confirmado e isolamento do trigger de replay. Um perfil de ponta inválido também foi rejeitado sem alterar a configuração anterior. Windows headless 28/28 e Qt 6.7 Release 48/48, logs `.work/c12-preset-headless-ctest.log` e `.work/c12-preset-ctest.log`. Timeout explícito de configuração, parâmetros de visualização próprios do serviço, validação USB física e catálogo ampliado seguem pendentes.

- O cliente IPC agora encerra a conexão após cinco segundos sem resposta e descarta os comandos pendentes. Um peer silencioso confirmou o timeout durante a configuração, a preservação do nome do preset confirmado, o descarte do Start enfileirado e a redescoberta da máscara no reconnect sem reexecutar o preset. Windows Qt 6.7 Release 48/48 para a mudança de produção e TestLocalService dirigido com o cenário de timeout aprovado. Logs `.work/c12-timeout-ctest.log` e `.work/c12-timeout-peer.log`.

- Single no IPC passou a respeitar a configuração Triggered sem alterar o modo selecionado. A conclusão é publicada depois do fechamento pelo worker. O teste rejeita Single em Roll, arma uma captura via IPC e rearma via controlador Qt, valida exatamente um bloco por arquivo e verifica cancelamento assíncrono seguido de estado idle. Windows headless 28/28, Qt 6.7 Release 48/48 para a mudança do daemon e TestLocalService dirigido para o rearme pelo Qt. Logs `.work/c12-single-headless-ctest.log`, `.work/c12-single-ctest.log` e `.work/c12-single-qt-ctest.log`. Single e cancelamento com o Hantek físico ainda pendentes.

## C06 — Retenção de blocos no daemon

O daemon mantém um histórico em RAM com orçamento configurável de 16 MiB por padrão, retenção de blocos completos, reaproveitamento de buffers na expiração e contadores de expiração e perda de publicação. O produtor submete primeiro ao gravador e o histórico não aguarda o lock de leitura. O IPC permite consultar uma geração e ler páginas de um bloco sem acessar o preview. O teste simulado usa 256 KiB, força expiração, confirma o limite contabilizado e lê os 4.000 pontos do CH2. A consulta com geração obsoleta é rejeitada. Windows headless 28/28 e Qt 6.7 Release 48/48, logs `.work/c06-history-ctest.log` e `.work/c06-history-gui-ctest.log`. A memória temporária de cópia fica fora da métrica de retenção. C06 segue aberto para regiões multibloco, testes de contenção e custo em aquisição, medição de RSS, perfis embarcados e integração do histórico à interface.

- O IPC `history_range` consulta até quatro sequências por resposta sob uma única geração. O teste confirma dois blocos de 4.000 pontos recuperados juntos após uma sequência expirada, com fronteiras preservadas, e distingue canal ausente de bloco expirado. Também rejeita pedido cujo intervalo de sequências ultrapassa 64 bits. Windows headless 28/28 e Qt 6.7 Release 48/48, logs `.work/c06-range-ctest.log` e `.work/c06-range-gui-ctest.log`. Páginas de um bloco maior que 4.000 pontos seguem acessíveis via `history_block`; a seleção no Qt e o DSP multibloco continuam pendentes.

- C19 executou nove gravações simuladas de oito canais com e sem histórico e consulta de regiões concorrente. Todos os arquivos passaram pela verificação e o orçamento de 16 MiB atingiu o limite de retenção sem ultrapassá-lo. Resultados, metodologia e comandos em [benchmark do histórico Windows](../benchmarks/history-windows.md).

- Com um destino Windows via named pipe intencionalmente bloqueado durante a captura, o teste de integração exercitou a política `drop` e confirmou que o prefixo persistido é legível e que o descarte da cauda aparece como lacuna terminal. O teste exige recusas contabilizadas, ausência de abandonos após reabrir a drenagem e falha na verificação estrita. Windows headless 29/29 e Qt 6.7 Release 49/49, logs `.work/c08-stall-headless-ctest.log` e `.work/c08-stall-gui-ctest.log`. O destino lento foi simulado no transporte de escrita. Ainda faltam ensaios em disco físico e em Linux.

## C07 — Trailer de conclusão no fluxo de aquisição

A CLI e o daemon passaram a gerar trailer por padrão quando a captura fecha com dados e sem falha, preservando a sinalização de lacuna terminal. Os testes verificam o trailer e o tamanho de capturas limitadas por amostras, além do fechamento de uma gravação contínua e de duas capturas Single pelo daemon. Windows headless 29/29 e Qt 6.7 Release 49/49, logs `.work/c07-trailer-ctest.log` e `.work/c07-trailer-gui-ctest.log`. Rotação no fluxo comum, checkpoints de manifesto e política de sincronização durável seguem abertos.

- O rotator passou a publicar manifestos individuais e checkpoints atômicos após fechar segmentos. O teste intercala duas sessões em um diretório, confirma o checkpoint parcial, o fechamento independente e a recusa de reutilização em modo exclusivo. Windows headless 29/29 para a mudança de produção e TestCaptureRotation dirigido para o novo cenário. Qt 6.7 Release 49/49 com o cenário incluído. Logs `.work/c07-manifest-{ctest,target-ctest,gui-ctest}.log`. A integração do rotator à aquisição, reconstrução após crash, verificação nativa em Linux e sincronização durável permanecem abertas.

- Na CLI de aquisição, `--rotate-bytes N` define o limite de dados por segmento, aplicado entre blocos. `--verify` verifica cada segmento e a CLI informa o caminho do manifesto. O teste de argumentos verifica uma sessão simulada de 8.001 amostras em três segmentos com trailers. Windows headless 29/29 e Qt 6.7 Release 49/49. Logs `.work/c07-rotate-cli-ctest.log` e `.work/c07-rotate-cli-gui-ctest.log`. A integração ao daemon e a verificação com hardware permanecem abertas.

- O daemon aceita `rotate_bytes` em `start` e informa o primeiro segmento e o manifesto no status. O TestLocalService iniciou e parou uma gravação simulada pelo IPC, reabriu todos os segmentos e verificou um bloco e trailer em cada um. Também rejeitou zero, frações e rotação sem gravação. Qt 6.7 Release, log `.work/c07-daemon-target-ctest.log`.

- A configuração do serviço no Qt Quick oferece limite de segmento em MiB e mostra o caminho do manifesto. O TestLocalService confirmou que o controlador Qt inicia e encerra uma gravação simulada com a política escolhida e publica um novo manifesto. O teste de múltiplos segmentos usa o IPC diretamente. Windows Qt 6.7 Release 49/49, log `.work/c07-gui-rotation-ctest.log`.

- O teste de argumentos encerra à força o processo de aquisição depois de observar o checkpoint e a abertura do segundo segmento. O manifesto retido indica `Interrupted` e `final: false`, e a auditoria classifica como completos os segmentos listados. A CLI também registra a causa de encerramentos anormais detectados durante a aquisição. A interrupção na janela exata da substituição do manifesto e sua reconstrução a partir dos segmentos continuam abertas. Windows Qt 6.7 Release 49/49, log `.work/c07-interruption-ctest.log`.

- `librescope_recovery --rebuild-manifest <base.lsrec>` emite JSON na saída padrão com a ordem, integridade e contagens auditadas dos segmentos encontrados. A reconstrução sempre indica `final: false`, pois os arquivos remanescentes não demonstram onde a sessão terminou. O TestRecoveryInterruption validou no Windows a reconstrução com manifesto corrompido, segmento ausente e último segmento sem trailer, preservando os arquivos originais.

- A reconstrução inclui tamanho, CRC32 integral, parâmetros de aquisição por segmento e sequências verificadas, com indicação de descontinuidades entre arquivos. O TestRecoveryInterruption compara o checksum com zlib em um segmento maior que o buffer de 64 KiB. A CLI `--audit` também retorna as sequências verificadas. TestAcqdArguments confronta esses limites com o checkpoint preservado depois de encerrar o processo à força.

- C07/C19, Windows MinGW Release em `26369c2`. Seis pares alternados de gravação sintética com 512 blocos e oito canais, 134.236.288 bytes por arquivo, sem sincronização durável. O mesmo `CaptureWriter` foi medido com CRC incremental durante a escrita e com CRC obtido por releitura após fechar. Medianas de escrita, fechamento com checksum e total, respectivamente: 318,6 / 294,7 / 615,3 ms com releitura e 570,4 / 0,15 / 570,6 ms com CRC incremental. Os 12 arquivos tiveram o mesmo tamanho e CRC32 recalculado. A medição exclui publicação do manifesto e aquisição USB. QEMU compilava em paralelo no host, e a releitura usava dados recém-gravados. Fonte e dados locais em `.work/c07-segment-crc-bench.cpp` e `.work/c07-segment-crc-bench.csv`.

- Repetindo esse benchmark após passar o CRC IEEE a processar oito bytes por iteração em little-endian, as medianas foram 102,2 / 90,7 / 192,0 ms com releitura e 151,4 / 0,14 / 151,5 ms com CRC incremental. Os arquivos conservaram o mesmo CRC32 da rodada anterior. A comparação entre algoritmos usa duas rodadas distintas. TestAcqdArguments, TestRecoveryInterruption, TestCaptureRotation e TestLsrecIntegrity passaram no Windows. Dados locais em `.work/c07-segment-crc-slicing-bench.csv`.

- Em `d8363ea`, Windows Qt 6.7 Release passou nos 49 testes. A comparação bit a bit do CRC cobre 520 combinações de alinhamento e comprimento, com semente explícita e cálculo em partes. Log `.work/c07-crc-full-ctest.log`. A inspeção PnP confirmou o Hantek presente com `DSO6CDE` 3.4.7.0 e código de problema zero. Esta rodada usou aquisição simulada e replay.

- Alpine Linux x86-64 em QEMU, revisão `3cc68e6` conferida por SHA-256, build headless Release. Passaram 26 de 28 testes, incluindo TestAcqdArguments (rotação com `--sync-on-close`), TestCaptureRotation e TestCaptureDurabilityAndFaults. TestRecordingStall foi pulado e TestPortableDiagnostics falhou pela ausência do arquivo `udev/99-hantek1008c.rules` na cópia de teste. Log `.work/linux-sync-resume-0f0bed10cd654568817525bdd9d13553/serial.log`. O ensaio valida o fechamento normal no convidado Linux. A perda de energia e os metadados do diretório continuam fora desta evidência.

- A repetição com os dois conjuntos de recursos versionados (`udev` e `installer`) passou em 27 testes, com TestRecordingStall pulado. O mesmo build confirmou TestPortableDiagnostics e a rotação com `--sync-on-close`. Log `.work/linux-sync-packaging-32156e591f8b45579f8edabd44088d2d/serial.log`.

- No Windows, o TestCaptureRotation bloqueia a substituição do checkpoint pelo sistema de arquivos e confirma o retorno `IoError`, a preservação byte a byte do manifesto anterior, a integridade dos dois segmentos e a remoção do temporário. Esse cenário cobre falha de publicação. Ainda falta injetar uma interrupção do processo entre a preparação e a substituição do manifesto.

- A CLI e o daemon aceitam rotação por duração, combinável com o limite por tamanho. Uma captura simulada de dois segundos com limite de um segundo verificou pelo menos dois segmentos e o manifesto final. No Windows passaram TestAcqdArguments, TestLocalService e TestCaptureRotation. Log `.work/c07-timed-ctest.log`.

- O Qt Quick expõe os limites por duração e por tamanho na configuração do serviço. O TestLocalService iniciou pelo controlador Qt uma captura simulada com limite de um segundo, aguardou o checkpoint, parou e reabriu todos os segmentos presentes no manifesto final. A auditoria classificou cada segmento como completo. Windows Qt 6.7 Release 49/49, log `.work/c07-gui-timed-ctest.log`. O teste configura o controlador diretamente. O acionamento do campo QML por toque e a aquisição física ainda aguardam ensaio.

- Os campos de rotação usam controles com botões de 44 × 44 px. TestQuickSmoke e TestQuickSoftwareSmoke confirmaram no Windows que um toque simulado em `+` altera a duração de zero para um segundo. Log `.work/c07-touch-ctest.log`. Na mesma verificação, o PnP identificou o Hantek `0783:5725` presente, código de problema zero, com o driver do fabricante `DSO6CDE` 3.4.7.0. O ensaio via libusb/WinUSB ficou pendente.

- A CLI aceita `--disk-reserve-bytes N` com ou sem rotação. No Windows, TestAcqdArguments confirmou recusa com diagnóstico e sem criar arquivos quando a reserva excede o espaço livre. Com a reserva desativada, a captura de um segmento foi verificada. TestCaptureRotation também passou. Configuração pelo daemon e pela GUI continua pendente.

- O daemon recebe `disk_reserve_bytes` e o Qt Quick oferece **Reserva de disco (MiB)**. TestLocalService confirmou a rejeição da captura quando a reserva excede o espaço livre e iniciou pelo controlador Qt uma nova gravação com reserva explicitamente desativada, publicando seu manifesto. TestLocalService e os dois testes Qt Quick passaram no Windows. Log `.work/c07-gui-reserve-ctest.log`.

- A sincronização opcional é configurável pela CLI, pelo IPC e pelo Qt Quick. O gravador sincroniza o arquivo no fechamento e o conteúdo temporário do manifesto antes da publicação de cada checkpoint. Windows Qt 6.7 Release passou nos 49 testes em `3cc68e6`, incluindo CLI, rotação, durabilidade e integração com o daemon. Log `.work/c07-sync-full-ctest.log`. Esses testes validam o fluxo normal, sem simular perda de energia ou comprovar persistência dos metadados do diretório.

- C15, Alpine Linux x86-64 em QEMU, revisão `78d7631` conferida por SHA-256. A compilação headless de `librescope_doctor` e `hantek_cli` e o `TestDoctorPassive` passaram com e sem controladora USB virtual. Sem controladora, a execução direta registrou `LIBUSB_ERROR_OTHER` na inicialização e retornou 1. Com `qemu-xhci` e sem Hantek, a enumeração terminou com um aviso de ausência e retornou 0. Logs locais em `.work/linux-doctor-00cfd7f973c4471dba788bad84bb87fe/serial.log` e `.work/linux-doctor-xhci-13014a94e1cc40908645902a220e9c86/serial.log`. Os ensaios cobrem o modo passivo no Linux e os códigos de retorno do atalho, com a validação ativa em bancada ainda pendente.

- Windows x86-64, Qt 6.7.0 e MinGW 13.1, revisão `0ca846a`. A compilação completa em `build_qt6_official` e os 50 testes registrados no CTest passaram em 18,40 s com `QT_QPA_PLATFORM=offscreen` e `ctest --test-dir build_qt6_official -j 4 --output-on-failure`. A execução inclui serviço local, firmware por transporte simulado/replay USB, gravação, exportação e smoke tests Qt. O ensaio de aquisição física sob WinUSB permanece pendente.

- C20, Windows MinGW x64, revisão `7f1a2b7`. Instalação CMake em caminho com espaços, acentos e caracteres chineses, execução a partir do diretório temporário com PATH restrito aos diretórios do Windows. Passaram doctor via CLI, simulador e gravação de nove blocos (36.000 amostras, zero lacunas); o verificador aceitou estrutura, CRC e trailer normal. O exportador instalado leu a captura e produziu 36.000 linhas CSV, além dos cabeçalhos, em caminho Unicode. Qt portátil e aquisição física não foram exercitados nesse ensaio.

- C20, Windows x64, Qt 6.7.0, revisão `2f823e4`. O ZIP local do CPack foi extraído fora do checkout em caminho Unicode com espaços. Com PATH restrito ao Windows e CWD no diretório temporário, `hantek_cli --doctor --json` retornou sucesso e `hantek_quick --software` carregou a janela QML e informou API de renderização Software. O processo foi encerrado pelo teste após três segundos. SHA-256 do ZIP: `3A0B6BC0E91678F2E2191D1C6C0CA5EAE51EECDB7BE8E5D6208D7D25657A1546`. A validação foi feita na VM atual e não substitui uma instalação em máquina limpa ou o ensaio de interação na interface empacotada.

- C11/C20, Windows x86-64, Qt 6.7.0 e MinGW 13.1, revisão `6f8212e`. Build completo e 52/52 testes registrados passaram em 22,36 s com `QT_QPA_PLATFORM=offscreen` e `ctest --test-dir build_qt6_official -j 4 --output-on-failure`. A rodada integra metrologia, FFT, X–Y, serviço local, replay USB, gravação, exportação e instalação headless em caminho Unicode. Não inclui troca do driver nem aquisição física.

- C13, Windows x86-64 com Qt 6.7.0 e MinGW 13.1, revisão `7afb046`. Build completo e 52/52 testes em 21,74 s com `QT_QPA_PLATFORM=offscreen` e `ctest --test-dir build_qt6_official -j 4 --output-on-failure`. `TestSessionDocument` restaura configurações e REF em processo filho usando caminhos Unicode e verifica taxa, lacuna, metadados da calibração e saída do gerador desligada. `TestReportGenerator` verifica recorte, gravação de PNG/JPEG, preservação do destino e erros retornados ao controlador. O smoke QML abre os diálogos em offscreen. A interação com o seletor nativo, o Linux Qt e o hardware permanecem fora desta rodada.

- C20, builds headless Windows Release em árvores novas com MinGW GCC 16.2 x86-64 e i686 (`C:\mingw64_msvcrt_posix` e `C:\mingw32_msvcrt_posix`). Ambos passaram em 32/32 testes, incluindo a instalação em caminho Unicode. Em x86-64, `objdump -p` confirmou que CLI, daemon, exportador e doctor não importam DLLs Qt. A configuração nova reproduziu o destino de instalação indefinido, corrigido em `36da03a`. O teste i686 passou após a comparação dos bits armazenados dos coeficientes de calibração em `66d5021`.

- C07/C20, Windows x86-64, Clang 23.1.3 MinGW Debug, `e449549`. `ENABLE_SANITIZERS=ON` selecionou UBSan em modo trap após falharem as sondas dos runtimes. A primeira suíte instrumentada apontou oito falhas. O GDB localizou referências desalinhadas a campos compactados do LSREC e a rodada com a correção passou em 32/32 testes, em 11,06 s. A instalação do Clang não contém as bibliotecas `libclang_rt.asan_dynamic.dll.a` e `libclang_rt.asan_dynamic_runtime_thunk.a` para o alvo MinGW x86-64. Esta rodada cobre UBSan, aquisição simulada e replay.

- C15/C16, Windows x86-64, executáveis headless GCC 16.2. `librescope_doctor --json` enumerou o Hantek `0783:5725` via libusb 1.0.30 e encontrou a configuração 1, interface 0, bulk IN `0x81` e OUT `0x02`, ambos de 64 bytes. O Windows reportou serviço `DSO6CDE`, INF `oem30.inf`, versão 3.4.7.0 e código de problema 0. A execução separada com `--claim` retornou 1 e `LIBUSB_ERROR_NOT_SUPPORTED` na etapa de acesso, com instrução de vincular WinUSB. Essa evidência cobre a distinção entre enumeração e acesso com o driver proprietário. O teste ativo com WinUSB segue pendente.

- C07/C13/C14/C20, Windows x86-64, Qt 6.7.0 e MinGW 13.1, revisão `12917ea`. Build completo seguido de 52/52 testes em 21,76 s com `QT_QPA_PLATFORM=offscreen`. A rodada inclui a correção de alinhamento LSREC, persistência de preferências, sessão QML válida/corrompida, exportação QML por cursores e preservação do CSV anterior, além da geometria dos alvos de sessão em 800×480. As confirmações dos seletores são acionadas pelo teste. O seletor nativo em uma sessão gráfica e o toque físico permanecem pendentes.

### C19 — Perfis sintéticos de escrita e replay LSREC

Windows 10 Pro 19045 x64 em QEMU, com AMD EPYC-Milan, 12 CPUs lógicas e 32 GiB. Build headless Release em `6cc731d`, MinGW GCC 16.2. Três rodadas de oito perfis, com ordem inversa na segunda. Cada processo grava mil blocos de 500 amostras por canal, fecha o arquivo, abre o índice e lê 500 janelas pseudoaleatórias de mil amostras para 512 colunas. A VM Alpine instrumentada compilava em paralelo. O cache do sistema não foi limpo entre escrita e leitura. JSON e CSV locais em `.work/goal-bench-json/matrix-6cc731d/`.

Valores em µs. Cada coluna mostra a mediana das três rodadas para a métrica indicada.

| Canais | Formato | Sync no fechamento | Escrita P50 | Escrita P95 | Fechamento | Abertura e índice | Busca P95 |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | float32 | Não | 0,90 | 1,60 | 97,10 | 11.509,40 | 357,20 |
| 1 | float32 | Sim | 0,90 | 1,80 | 15.499,40 | 13.798,80 | 380,80 |
| 1 | raw16 | Não | 0,70 | 1,00 | 117,10 | 9.889,00 | 366,50 |
| 1 | raw16 | Sim | 0,70 | 1,10 | 13.744,90 | 10.559,90 | 386,80 |
| 8 | float32 | Não | 6,00 | 60,00 | 137,50 | 27.260,00 | 454,70 |
| 8 | float32 | Sim | 6,20 | 64,70 | 36.849,60 | 26.652,00 | 469,90 |
| 8 | raw16 | Não | 4,10 | 50,60 | 126,60 | 19.847,50 | 522,90 |
| 8 | raw16 | Sim | 4,10 | 43,00 | 24.294,10 | 22.413,80 | 497,40 |

Raw16 reduziu a latência de escrita e de indexação nos quatro pares. Float32 teve menor P95 de busca em cada par. A sincronização ocorreu no fechamento e acrescentou de 13,6 a 36,7 ms em relação às medianas sem sync. Os resultados cobrem o arquivo sintético local, sem USB físico, medição de energia ou concorrência com o daemon de aquisição.

### C09/C19 — Reutilização de blocos em buscas repetidas

Em Windows x64 QEMU, build headless Release MinGW 16.2, `6000d41`. A captura sintética raw16 de oito canais tem mil blocos de 500 amostras por canal. O benchmark repete 500 intervalos pseudoaleatórios de mil amostras para 512 colunas. O cache do sistema operacional permanece ativo. Uma execução por limite, com o Alpine instrumentado compilando em paralelo. Logs locais em `.work/goal-bench-json/cache-limit-*.json`.

| Limite do cache interno | Ocupação estimada | Acertos nas duas passagens | P50 repetição | P95 repetição |
| ---: | ---: | ---: | ---: | ---: |
| 0 MiB | 0 | 0 | 446,3 µs | 537,3 µs |
| 4 MiB | 4.190.592 B | 0 | 387,2 µs | 562,3 µs |
| 16 MiB | 16.762.368 B | 1.054 | 296,2 µs | 468,3 µs |
| 32 MiB | 24.245.568 B | 2.026 | 19,0 µs | 26,6 µs |

O limite de 32 MiB comportou todos os blocos usados na primeira passagem. O limite de 4 MiB reteve blocos, mas a ordem de busca não gerou acertos. A ocupação cobre os blocos armazenados, com metadados e os vetores de amostras decodificadas, e representa uma estimativa parcial da memória total do processo.

- Em `1eb8ca9`, a suíte headless Windows x64 Release passou em 33/33 testes em 10,30 s, incluindo o benchmark e o pacote instalado em caminho Unicode. A exportação instalada gera CSV idêntico pelos hashes SHA-256 com cache padrão e com limite zero. O teste de replay comprova que o orçamento para um bloco completo não admite um bloco maior com cauda ADC, embora a leitura desse bloco siga disponível. O smoke offscreen/software do Qt Quick verificou separadamente a exibição da memória do cache durante a navegação.

- Windows x64 com Qt 6.7 e MinGW 13.1, revisão `4065c07`. Build completo e 52/52 testes em 22,04 s, com `QT_QPA_PLATFORM=offscreen`. A rodada inclui o cache limitado no replay e na exportação instalada, o indicador de memória Qt, o benchmark headless em Release e as transições Single/Roll com rejeição de flags inválidas pelo daemon. A aquisição usa simulador e replay.

- C07/C20, Windows x64, Clang 23.1.3 MinGW Debug, revisão `ec296c5`. UBSan em modo trap, 33/33 testes em 34,26 s. A rodada inclui as últimas alterações de replay, exportação, integridade e o benchmark headless. O CTest gerado dá 45 s às operações longas do teste de interrupção e 160 s ao cenário completo nessa configuração instrumentada. `TestRecoveryInterruption` passou em 11,30 s. O runtime ASan do Windows não está instalado.

- C07/C20, Alpine Linux 3.22 x86-64 em QEMU TCG, Clang 20.1.8 com `compiler-rt`. Build Debug headless da revisão `e449549` com ASan e UBSan ativos. Na suíte, 27 passaram, TestRecordingStall foi pulado e TestRecoveryInterruption excedeu sua janela inicial. A repetição isolada usou os mesmos binários e o script de `ec296c5`, com 120 s por operação. O teste interrompeu a escrita temporária, recuperou e verificou os 256 blocos, reconstruiu o manifesto e exportou um CSV. A VM retornou `SANITIZER_RESULT=0`. Logs em `.work/goal-linux-sanitize-clang-resume-e449549/serial.log` e `.work/goal-linux-sanitize-recovery-long/serial.log`. Revisões posteriores ainda exigem revalidação no Linux.

- C07/C19, Windows x64 QEMU com MinGW 16.2 Release em `953a43e`. Cinco execuções da fixture de 64 MiB e 256 blocos sem trailer do teste de recuperação. As medianas, incluindo abertura de processos, foram 52,18 ms para auditoria da origem, 147,80 ms para recuperar e publicar e 55,14 ms para verificar a saída. A auditoria com código 2 era esperada para a origem interrompida. Recuperação e verificação retornaram zero em todas as execuções. O ensaio manteve o cache do sistema operacional e a VM Alpine em execução.

- Windows x64, MinGW 16.2 Release headless, revisão `3f0ea40`. A suíte completa passou em 33/33 testes em 10,38 s. A rodada inclui o teste atualizado de interrupção, preservação do timestamp inteiro na recuperação, replay com alterações de máscara e exportação de amostras não finitas. A aquisição usa simulador e replay.

- C07/C20, Alpine Linux x86-64 em QEMU TCG, Clang 20 com ASan e UBSan, revisão `3f0ea40`. Dos 30 testes, 28 passaram, o teste de pipe nomeado Windows foi pulado e o benchmark excedeu o limite de 30 s. O teste de interrupção passou em 117,29 s na primeira execução da suíte. Log local em `.work/goal-linux-sanitize-current-3f0ea40/serial.log`.

- C20, teste compartilhado de instalação headless. Windows Qt/MinGW passou em 3,13 s e Alpine Linux com os binários instrumentados de `3f0ea40` passou em 3,68 s. O teste instalou em prefixo com Unicode e espaços, executou o doctor passivo e verificou gravação simulada, integridade e exportação de 4.000 amostras a partir de outro diretório. O CSV teve o mesmo SHA-256 com cache padrão e zerado. O doctor Linux retornou `LIBUSB_ERROR_OTHER` na VM sem controladora USB, condição conferida pelo teste. Log Linux em `.work/goal-linux-install-retry/serial.log`. A instalação no Raspberry Pi e a execução com USB físico seguem sem evidência nesta rodada.

- C11/C19, Windows x64 MinGW 13.1 Release. Cinco execuções por versão do benchmark sintético de medições nos oito canais, com 100 iterações por tamanho. Após eliminar a cópia do vetor na entrada de `SignalProcessor`, as medianas de p50/p95 por rodada passaram de 273/370 para 249/275 µs em 4 mil amostras por canal, de 1.378/1.736 para 1.315/1.410 µs em 20 mil e de 7.523/8.919 para 6.716/7.773 µs em 100 mil. Uma VM QEMU também estava em execução durante a campanha. Os dados sintéticos e a matemática das medidas foram preservados. Logs locais em `.work/dsp-span-before-*.json` e `.work/dsp-span-after-*.json`. Os testes de contrato, correções, vinte medidas e benchmark passaram, incluindo saturação com códigos ADC.

- C19/C20, o benchmark isolado de `3f0ea40` com ASan e UBSan completou as sete etapas em 346,25 s no Alpine Linux em QEMU TCG. O CTest passa a dar 600 s ao benchmark instrumentado Linux e mantém 30 s nas outras configurações. A repetição pelo CTest com os mesmos binários e o novo limite passou em 357,35 s. Logs em `.work/goal-linux-install-smoke/serial.log` e `.work/goal-linux-benchmark-ctest/serial.log`.

- Windows x64, Qt 6.7 e MinGW 13.1 Release, revisão `b443b5a`. Build completo e 52/52 testes em 76,86 s, com Qt offscreen e a VM Alpine instrumentada em paralelo. A suíte revalida a leitura das amostras por span, as medidas via serviço, replay e interface, a detecção de saturação a partir do ADC e a instalação headless. Logs locais em `.work/dsp-full-build.log` e `.work/dsp-full-test.log`.

- C08, `TestRecordingStall` agora exerce a pressão real no gravador em Linux com FIFO e em Windows com pipe nomeado. O leitor suspende a drenagem durante a captura simulada. O teste exige rejeição pela fila, zero abandonos, prefixo legível, exatamente uma lacuna terminal sem sequência de retomada e rejeição pela verificação estrita. Windows Release passou três vezes consecutivas. Alpine x86-64 em QEMU TCG, com o daemon de `3f0ea40` instrumentado com ASan e UBSan, passou em 7,20 s. Log em `.work/goal-linux-fifo/serial.log`.

- C08, `TestRecordingStallResume` reabre a drenagem antes do fim da aquisição. A captura precisa registrar rejeições da fila e fornecer pelo menos uma sequência legível posterior a uma lacuna, com contagem de lacunas consistente e falha na verificação estrita. Windows Release passou em 3,49 s. O daemon instrumentado de `3f0ea40` no Alpine emulado passou três vezes, de 41,22 a 41,46 s, após aumentar o limite da inspeção de 8 para 30 s. Logs em `.work/goal-linux-fifo-resume-retry/serial.log`. A origem dos dados é o simulador em ambos os sistemas.

- C07/C11/C19/C20, Alpine x86-64 em QEMU TCG, Clang 20 Debug com ASan e UBSan, build headless incremental da revisão `cc4678b`. Dos 31 testes registrados, 30 passaram e o teste ainda limitado ao pipe Windows foi pulado nessa revisão. O benchmark completo passou em 315,13 s e a recuperação de gravação interrompida em 105,80 s. O smoke da instalação headless em caminho Unicode passou em 3,02 s. A VM encerrou com `SANITIZER_RESULT=0`. Log em `.work/goal-linux-sanitize-current-cc4678b/serial.log`. A VM seguinte usa `2a692dc` para revalidar a reconstrução de manifesto e os testes POSIX de fila.

- C08/C09/C20, Windows x64, Qt 6.7 e MinGW 13.1 Release, revisão `9e1116f`. Build completo e 53/53 testes em 79,25 s. O smoke instalado executa recuperação fora da pasta de executáveis, confirma o SHA-256 do original e compara o CSV recuperado ao da captura original. A suíte verifica a recuperação individual de um prefixo íntegro seguido por dados inválidos e a preservação das duas fronteiras de perda na exportação Qt Quick. Logs em `.work/package-full-build.log` e `.work/package-full-ctest.log`.

- C08/C09/C20, Alpine x86-64 em QEMU TCG com Clang 20 Debug, ASan e UBSan, revisão `2a692dc`. Os seis testes headless direcionados passaram em 153,47 s. A fila com FIFO registrou perda terminal em 6,70 s e retomada em 39,68 s. A recuperação após interrupção e reconstrução de manifesto passou em 98,08 s, seguida por replay indexado, exportação e instalação. A VM retornou `SANITIZER_RESULT=0`. Log em `.work/goal-linux-sanitize-current-2a692dc/serial.log`. A revisão `9e1116f` tem uma rodada separada para revalidar o salvamento do prefixo de um segmento corrompido e a recuperação pelo pacote instalado.

- C08/C09/C20, Alpine Linux x86-64 em QEMU TCG com ASan e UBSan, revisão `9e1116f`. Os quatro testes selecionados passaram, incluindo recuperação de prefixo íntegro após corrupção em 100,07 s e recuperação pelo pacote instalado em 3,60 s. A instalação verificou os hashes da captura original e dos CSVs em caminhos Unicode. Log em `.work/goal-linux-sanitize-current-9e1116f/serial.log`, com `SANITIZER_RESULT=0`.
