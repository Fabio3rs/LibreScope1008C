# Consolidação pós-review

Base local conferida: `c23a3f76d069d36a6673a1b226d8b828040d2269`. G40 está reaberta. A matriz abaixo é o estado inicial da revalidação. As referências da tabela G registram pistas históricas; cada teste precisa ser vinculado ao código e ao ambiente que realmente executou antes de avançar para `testado offline`, `integrado`, `validado fisicamente` ou `aceito`.

O relatório de review citado no plano ainda não foi localizado no checkout. Os achados abaixo são os transcritos no plano e têm reprodução ou inspeção indicadas por linha. A consulta ao run remoto por URL retornou 404. Os números de CTest, metas de FPS, duração de gravação e resultados de bancada da [auditoria anterior](../parity/final-parity-audit-report.md) permanecem referências históricas pendentes de reprodução e atribuição a logs.

## Achados R01–R11

| ID | Estado inicial | Evidência ou hipótese a conferir | Próximo teste |
| --- | --- | --- | --- |
| R01 | testado offline (índice e janela) | `8a5d3a0`, regressão raw16 com três faixas e máscara esparsa | C03, leitura sequencial, exportação e metadados de perfil |
| R02 | não iniciado | Leitura do cabeçalho tem timestamp, mas precisa ser verificada na janela e no exportador | C04, iniciar dentro de bloco e cruzar gaps |
| R03 | não iniciado | Cobertura de CRC e concordância entre leitores | C05, corromper campos plausíveis e truncar arquivo |
| R04 | não iniciado | Caminho do gravador real até rotação e trailer | C07, capturar pelo daemon e inspecionar arquivo e manifesto |
| R05 | não iniciado | Segurança de recuperação e diagnóstico de perda | C07/C08, falhas de I/O e colisão com origem |
| R06 | não iniciado | Origem dos dados de análise no serviço | C10, comparar dados integrais com preview reduzido |
| R07 | não iniciado | Distribuição de dados e isolamento de consumidores | C10, teste de serviço com redução visual e gravação simultânea |
| R08 | não iniciado | Presets, Single e estado aplicado | C12, aplicar preset simulado e verificar falha parcial |
| R09 | não iniciado | Metrologia e integração funcional | C11/C13, verificar ações reais e resposta a gaps |
| R10 | não iniciado | Integração de análise, sessões e formatos | C11/C13, round-trip pelo produto e revisão de metadados |
| R11 | reproduzido | Windows reconhece `0783:5725` como HANTEK1008 e informa serviço `DSO6CDE` via `DEVPKEY_Device_Service` | C15/C16, comparar diagnóstico do aplicativo com PnP e testar associação WinUSB autorizada |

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
