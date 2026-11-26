# Consolidação pós-review

Base local conferida: `c23a3f76d069d36a6673a1b226d8b828040d2269`. G40 está reaberta. A matriz abaixo é o estado inicial da revalidação. As referências da tabela G registram pistas históricas; cada teste precisa ser vinculado ao código e ao ambiente que realmente executou antes de avançar para `testado offline`, `integrado`, `validado fisicamente` ou `aceito`.

O relatório de review citado no plano ainda não foi localizado no checkout. Os achados abaixo são os transcritos no plano e têm reprodução ou inspeção indicadas por linha. A consulta inicial ao run remoto por URL retornou 404. Os números de CTest, metas de FPS, duração de gravação e resultados de bancada da [auditoria anterior](../parity/final-parity-audit-report.md) pertencem à rodada histórica. Os identificadores R do review posterior a `de67187` têm outra numeração.

## Estado do aceite em 26/11/2026

Revisão de código `87ec7ee`. Os testes e ensaios abaixo identificam suas próprias bases. G40 continua reaberta.

| Critério | Evidência já disponível | Validação restante |
| --- | --- | --- |
| C01 · Baseline | Windows Qt 6.7 Release 54/54 em `7bbf8b3`. A correção udev `459018d` passou em instalação sem privilégios. WSL2 Qt 6.4.2 Release 53/53 e headless Debug ASan/UBSan 34/34 em `0aafba2`. | Revalidar a matriz de CI Linux nativa na revisão final. |
| C02 · Matriz | Inventário, evidências por commit e 16 roteiros de G40 registrados abaixo. | Atualizar cada cenário com a revisão final e conferir a procedência das referências restantes. |
| C03 · Conversão | Raw16 V4 grava a transformação por canal. A bancada WSL2 confirmou ponta 10× e inversão em quatro segmentos. CSV, replay, GUI e relatório têm regressões de unidade com arquivos sintéticos. | Aferir a calibração em bancada com referência independente e validar transdutores físicos nos fluxos da GUI e do daemon. |
| C04 · Tempo e gaps | `5549bae` rejeita a junção por sequência após salto de 4,99 s. `791a8c2` separa tempo de chegada USB de continuidade. `b5972fa` unifica a classificação temporal intrabloco dos leitores LSREC. | Validar cursor e DSP sobre janelas com lacunas e preservar a proveniência do relógio original em gravações futuras. |
| C05 · LSREC | CRC de bloco e trailer V3, compatibilidade histórica e regressão de 328 truncamentos e 264 inversões de bit em `7b181bc`. V4 verifica a extensão de transformação. A recuperação preserva lacunas e a auditoria as distingue de corrupção. | Expandir as propriedades para outros layouts e comparar auditoria sequencial, índice e recuperação para cada classe. |
| C06 · RAM | `4cfea30` inclui reservas e referências dos leitores no total retido. Teste cobre orçamento de 1 MiB e publicação após liberar uma referência. | Medir RSS, alocações e P95/P99 sob gravação, consulta e DSP concorrentes, inclusive no perfil Pi. |
| C07 · Gravação | Fila configurável, trailer, rotação, reserva de disco e ensaios físicos curtos em Windows e WSL2. Há duas rodadas sustentadas em paralelo no WSL2, uma simulada e outra USB raw16. | Verificar duração integral e segmentos em cada rodada. Exercitar os casos restantes de falha e rotação pelo fluxo da GUI. |
| C08 · Recuperação | Recuperação exclusiva, falhas de I/O simuladas e lacunas identificáveis. `586b174` reproduz bloqueio com fila cheia e gravação ordenada após liberação. | Completar os ensaios de recuperação com aquisição física nas falhas previstas no plano. |
| C09 · Replay | Sessão de 256 MiB navegada sob teto de 128 MiB por processo no Windows e exportada no Linux com RAM menor que a sessão. | Repetir no perfil Pi e fechar a compatibilidade legada declarada, incluindo arquivos com lacunas. |
| C10 · Janela profunda | `7a93a9a` entrega 65.000 amostras contíguas à GUI via IPC, com preview de 512 pontos. Ensaio WSL2 mediu oito canais e gravou em paralelo sem perdas registradas. | Repetir sob carga prolongada e medir latência da GUI. Roll físico permanece limitado a blocos independentes enquanto faltar prova de continuidade. |
| C11 · DSP | FFT, MATH, medidas, cursores e X–Y têm regressões. `843405f` corrige diagnóstico de overflow de divisão. `9303e73` reutiliza a preparação da FFT. | Validar as operações de ponta a ponta sobre janelas com lacunas e sinais físicos conhecidos. |
| C12 · Presets e Single | Daemon simulado e controlador confirmam aplicação, rejeição e Single por armamento. | Exercitar rearme, cancelamento e presets em bancada e validar a análise automotiva com sinais reais. |
| C13 · Sessões e REF | Round-trip de referências e sessões, caminhos Unicode e seleção de exportação. Um novo processo restaurou unidade, taxa, lacuna, calibração e timestamp de 64 bits da referência em sessão nativa. | Conferir o relatório e as referências de uma sessão real em Windows e Linux e fechar o suporte aos formatos legados declarados. |
| C14 · GUI e touch | Smokes Quick nos dois sistemas, navegação de gaps a 800×480 e orçamento de RAM confirmado pelo daemon em `90460f3`. O teste de zoom após sair do quiosque passou em três repetições no WSLg e três no backend software. Em 1024×600, o teste no WSL2 recolhe e reabre o painel por toque em um alvo fixo de pelo menos 44×44 px e verifica o aumento da área do sinal. | Validar a interação e a latência em tela tátil física, incluindo o perfil Raspberry Pi. |
| C15 · Doctor | Handshake, claim e ARM 1.9 em Windows e WSL2. Regra udev aplicada automaticamente após reconexão USB/IP. Abertura negada sem `plugdev` e captura validada com o grupo. | Confirmar na instalação Linux nativa e no perfil Pi. |
| C16 · Driver | A troca para WinUSB por `DiInstallDevice` Unicode foi comprovada com diagnóstico e captura. | Encerrar o roteiro com retorno ao driver original, reconhecimento pelo Scope.exe e associação final registrada. |
| C17 · Engenharia reversa | ABI e probes x86 da FFT e MeasDll, inventário de binários e comparação parcial com tolerâncias. | Completar a reprodução diferencial para os formatos e casos restantes do plano. |
| C18 · Bancada e gerador | Captura Triggered/Roll em Windows e WSL2, incluindo o piloto USB raw16 de oito canais. Modelo do gerador e comandos exercitados em backend de teste. | Calibração rastreável, fluxo físico completo pela GUI, ensaio USB prolongado e medição elétrica de D0–D7 para G31. |
| C19 · Desempenho | Fórmulas corrigidas em `39c5573`, relatório de 27 casos verificado e A/B da FFT em `9303e73`. | Repetir medições com carga de produto e perfil Pi, incluindo a campanha sustentada e comparações de otimizações ainda candidatas. |
| C20 · Distribuição | Windows headless x64/x86 extraídos em caminho Unicode, Linux WSL2 instalado sem privilégios e pacote ARM64 headless executado no QEMU. | Validar o pacote na distribuição alvo do Pi e executar smoke na revisão candidata final. |
| C21 · G40 | Roteiros reabertos e evidências offline, integradas e físicas listadas por cenário. | Cruzar os critérios numerados com a revisão candidata final e fechar somente com a evidência correspondente. |

Em `87ec7ee`, o rebuild incremental Windows x64 usou GCC 13.1 e Qt 6.7.0. Os 54 testes de `build_qt6_official` passaram em 48,72 s com `ctest --parallel 2`, enquanto as duas gravações seguiam no WSL2. Logs locais em `.work/windows-87ec7ee-build.log` e `.work/windows-87ec7ee-ctest.log`.

Em `7bbf8b3`, a mesma configuração Windows passou **54/54** em 51,68 s. A rodada incluiu o smoke de instalação headless, o protocolo IPC, a fila instrumentada, a campanha de integridade V4 e os testes Qt Quick de toque em 1024×600. Logs locais em `.work/windows-7bbf8b3-build.log` e `.work/windows-7bbf8b3-ctest.log`.

## Achados R01–R11

| ID | Estado inicial | Evidência ou hipótese a conferir | Próximo teste |
| --- | --- | --- | --- |
| R01 | testado offline (índice e janela) | `8a5d3a0`, regressão raw16 com três faixas e máscara esparsa | C03, leitura sequencial, exportação e metadados de perfil |
| R02 | testado offline (janela e CSV) | `a3cf41b`, timestamp em três blocos, duas lacunas, mudança de taxa e máscara | C04, domínios de relógio, duração de lacuna, cursores/DSP e visualização |
| R03 | testado offline (payload e metadados V3) | `00b7e32`, CRC de bloco V3, leitura V1/V2 e migração | C05, codificação explícita dos campos, consistência do trailer e testes de limites |
| R04 | testado offline na CLI e no daemon, configuração disponível na GUI | Captura simulada com rotação e verificação por segmento, com início e parada também pelo controlador Qt | C07, validar rotação multissegmento pela GUI, interrupção e aquisição física |
| R05 | testado offline (recuperação exclusiva) | `fcc2864`, aliases, destino existente, concorrência e lacuna terminal | C07/C08, publicação temporária, falhas de I/O e validação integrada da fila |
| R06 | testado offline (serviço e replay) | Origem dos dados de análise no serviço | C10, comparar dados integrais com preview reduzido |
| R07 | testado offline (histórico não bloqueante desde `95aa14a`) | Distribuição de dados e isolamento de consumidores | C10, teste de serviço com redução visual e gravação simultânea |
| R08 | testado offline (daemon simulado) | Presets, Single e estado aplicado | C12, aplicar preset simulado e verificar falha parcial |
| R09 | testado offline (parcial; ver revalidação abaixo) | Metrologia e integração funcional | C11/C13, verificar ações reais e resposta a gaps |
| R10 | testado offline (parcial; ver revalidação abaixo) | Integração de análise, sessões e formatos | C11/C13, round-trip pelo produto e revisão de metadados |
| R11 | corrigido no doctor e na troca de driver; validado fisicamente em 25/11 (`bb56c81`) | Windows reconhece `0783:5725` como HANTEK1008 e informa serviço `DSO6CDE` via `DEVPKEY_Device_Service` | C15/C16, comparar diagnóstico do aplicativo com PnP e testar associação WinUSB autorizada |

### Revalidação dos achados de análise e sessões

| Achado | Evidência atual | Aceite pendente |
| --- | --- | --- |
| R06/R07 | `TestLocalService` exercita aquisição Roll simulada e mantém o preview em 512 pontos enquanto a análise recebe 4.000 amostras. A janela de quatro blocos coincide byte a byte com o histórico em ordem. FFT de 1 kHz fica dentro de um bin tanto no cliente do daemon quanto no replay LSREC. | Medir o isolamento dos consumidores sob carga e validar as fronteiras da análise segmentada nos cenários restantes do plano. |
| R08 | `TestLocalService` em `61e21cb`, Windows Qt e daemon simulado. O controlador só confirma o preset após o daemon responder com máscara e taxa esperadas. Rejeição durante aquisição preserva o preset confirmado. Com um servidor de teste silencioso, o timeout abandona o preset e a ação de início enfileirada. Dois armamentos Single, um via IPC e outro pelo controlador, geram arquivos distintos com um bloco íntegro e trailer. A transição para Roll limpa Single e produz pelo menos quatro blocos. | Confirmar configuração e gatilho em bancada USB e revisar a cobertura automotiva com sinais reais. |
| R09 | Windows Qt em `12917ea`. `TestTwentyMeasurements`, `TestFftIntegration`, `TestMathChannels`, `TestXyPlot` e `TestReferenceTrace` passaram. O teste QML alimenta amostras sintéticas e verifica as duas linhas exatas do CSV recortado. Um recorte vazio mantém o diálogo aberto e preserva o destino byte a byte. | Exercitar as ações de análise restantes pela interface, comparar sinais de bancada com referência metrológica e verificar a UX de indisponibilidade. |
| R10 | Windows Qt em `12917ea`. `TestSessionDocument` restaura em processo novo a configuração e a referência a 2 kHz, com lacuna, metadados de calibração e gerador desligado. O smoke QML salva, restaura a escala original e rejeita JSON corrompido preservando o estado. Os caminhos usam Unicode e caracteres reservados. | Validar o seletor nativo e Linux Qt, além da interoperabilidade legada que ainda carece de amostras verificadas. |
| R11 | Windows x64 em `12917ea`. O Hantek com driver `DSO6CDE` foi enumerado e a tentativa ativa retornou `LIBUSB_ERROR_NOT_SUPPORTED`, com diagnóstico específico. | Na rechecagem com o doctor do build MinGW x64, a libusb 1.0.30 inicializou e não enumerou o Hantek. O Windows reteve apenas o registro DSO6CDE com Present=False. Aguardar o dispositivo reaparecer na VM para confirmar WinUSB, acesso ativo e retorno ao driver original. |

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
| **G40** | Auditoria de paridade e revisão end-to-end | reaberto, revalidação em curso | Matriz dos 16 roteiros abaixo | C21 |

## C21 — Revalidação dos 16 roteiros de G40

Este quadro usa os critérios do [relatório histórico de G40](../parity/final-parity-audit-report.md). Os ensaios de software cobrem Windows x64 com Qt 6.7, simulador e replay, salvo quando indicado. As revisões e os logs das suítes estão nas seções correspondentes deste documento.

| Roteiro | Evidência da rodada atual | Aceite ainda pendente |
| --- | --- | --- |
| 01 · Conectar e configurar | Windows com WinUSB confirmado pelo PnP. O doctor reivindicou a interface 0 e leu o firmware ARM 1.9. Capturas físicas verificadas em Triggered CH1 e Roll de oito canais, com parâmetros e resultados registrados na revalidação de 25/11. `TestLocalService` cobre a configuração pelo daemon simulado. | Exercitar a configuração física pelo fluxo completo da GUI. |
| 02 · Captura Single | `TestLocalService` verifica armamentos distintos por IPC e controlador, cada um com um bloco e trailer, e transição para Roll. | Gatilho, cancelamento e rearme com sinal de bancada e dispositivo físico. |
| 03 · Pulso estreito no fim da janela | `TestPreviewEnvelope` separa índices do envelope e amostras. `TestIndexedCaptureReplay` exige o último pico de uma sessão multissegmento no overview e verifica uma janela com as amostras reais. | Comparar o mesmo pulso físico entre amostras, arquivo e preview. |
| 04 · Medidas e apresentação | `TestMeasurementCorrections` e `TestTwentyMeasurements` cobrem sinais analíticos. Os testes do serviço e de replay conservam as amostras integrais atrás do preview reduzido. | Reproduzir a sequência de alterações de V/div, zoom e pan sobre a mesma região em bancada. |
| 05 · Alternar fontes | `TestLocalService` verifica a limpeza de resultados ao sair do serviço e ao reiniciar a geração. Replay LSREC e USB gravado exercitam as rotas offline. | Transição integrada com USB ao vivo, incluindo recuperação após perda. |
| 06 · FFT e MATH | `TestLocalService` verifica a FFT de 1 kHz dentro de um bin e compara 4.000 amostras de análise com RAM e LSREC. Smokes verificam invalidação da janela com relógio desconhecido. | Repetir com sinais físicos e mudanças de configuração durante aquisição. |
| 07 · Cursores e X–Y | `TestCursorSystem` e `TestXyPlot` cobrem o cálculo. Os smokes verificam a ausência de medidas temporais sem relógio, inclusive cursores sobre REF. No replay, alternar por toque entre blocos vizinhos de uma lacuna atualiza cursores, FFT e MATH. | Confirmar alinhamento e deskew em bancada e com janelas largas cruzando lacunas. |
| 08 · Presets | `TestLocalService` confirma aplicação simulada, rejeição durante aquisição e preservação do preset confirmado após timeout. | Comparar configurações aplicadas e referências automotivas com sinais e aparelho reais. |
| 09 · Oito horas de gravação | Ensaios WSL2 de oito horas em execução com o simulador e com o Hantek via USB/IP. A auditoria parcial registrou trailers normais, sequência, CRC e zero lacunas nos segmentos fechados. A tentativa USB anterior encerrou por saturação da fila de 64 blocos. | Aguardar encerramento, conferir duração, RSS, descartes, espaço em disco, manifesto final e integridade dos segmentos. |
| 10 · Fechar e reabrir a GUI | `TestLocalService` verifica progresso da gravação após destruição do controlador, reconexão e zero descartes no ensaio de preview lento. | Repetir com a interface em uso físico e a aquisição USB sustentada. |
| 11 · Falhar e recuperar | FIFO e pipe induzem perdas terminais ou com retomada. A interrupção de processo, CRC inválido e recuperação de manifesto preservam a origem e sinalizam as perdas no CSV e no Qt Quick. | Reproduzir falhas de disco e de transporte durante aquisição física. |
| 12 · Sessão maior que a RAM | A GUI Windows navegou uma sessão sintética de 256 MiB sob teto de 128 MiB de memória por processo. A CLI Alpine validou e exportou a mesma sessão com 227,5 MB de RAM utilizável e sem swap. Os dois ensaios conferiram as 8.388.608 linhas de dois canais. | Medir a navegação da GUI com RAM física menor que a sessão no perfil alvo, incluindo o Raspberry Pi. |
| 13 · Compatibilidade de arquivos | Testes locais cobrem leitura e escrita dos formatos implementados e verificam quando a exportação legada precisa rejeitar uma lacuna. | Abrir no programa original cada direção prometida com fixtures verificadas e registrar diferenças. |
| 14 · Gerador físico | `TestDigitalPattern` e `TestGeneratorBackend` cobrem codificação e comandos no backend de teste. | Medir D0–D7, período, repetição e parada no hardware com referência externa. |
| 15 · Sessão e relatório | `TestSessionDocument` verifica round-trip. O smoke Qt testa recorte exato, erro de recorte vazio e exportação integral por índice quando a taxa é desconhecida. | Comparar relatório, configuração e referência de uma sessão real em ambas as plataformas de interface. |
| 16 · Tela pequena | Smokes Qt offscreen exercitam 800×480, 1024×600 e tamanhos desktop, com toque sintetizado no replay. | Fluxo completo em tela tátil e validação de desempenho no Raspberry Pi. |

### Roteiro 09 — Gravação sustentada (primeira tentativa interrompida)

- Iniciado em 24/11/2026 às 20:09:16 UTC, Windows x64 MinGW 16.2 Release, revisão `98db6fb`, PID inicial 17720. Simulador em Roll, oito canais, taxa configurada de 8 kSa/s por canal, Float32, duração de 28.800 s, rotação a 256 MiB, sincronização no fechamento, reserva de 8 GiB e política de parar em caso de fila cheia. O ensaio curto anterior gravou 440.000 amostras agregadas em seis segundos, sem perdas. A projeção de aproximadamente 8,5 GB cabe no espaço livre inicial de 20,1 GB.
- O monitor coleta a cada 30 s working set, pico, memória privada, quantidade de arquivos e espaço livre. No primeiro ponto após iniciar, o working set foi de 6,35 MB. Ao terminar, o monitor exige fechamento normal, zero descartes e lacunas, contagem consistente entre manifesto e segmentos, verificação de cada segmento e abertura integral do manifesto com verificação dos CRCs, seguida da exportação de 16 amostras. Saída do daemon, telemetria e resultado ficam em `.work/soak-roll-8h-20261124-200916/`. O ensaio usa o daemon headless e dados simulados. A aceitação permanece pendente do término e da verificação.
- No primeiro checkpoint, `final=false`, o segmento de 268.461.808 bytes contém 8.380 blocos consecutivos (sequências 0–8.379), 8.380.000 amostras por canal e trailer normal. A CLI verificou todos os blocos sem lacunas ou corrupção. A leitura independente com zlib confirmou o CRC32 `a9c278a5` do segmento inteiro. Aos 931 s, o daemon tinha aberto o segundo segmento e usava 6,73 MB de working set.
- Aos 1.862 s, o segundo segmento fechou normalmente com 8.380 blocos e sequências 8.380–16.759, em continuidade com o anterior. A CLI confirmou zero lacunas e zero blocos corrompidos. A leitura independente com zlib confirmou CRC32 `02559f5d` e 268.461.808 bytes. Os dois segmentos fechados somaram 16.760 blocos. O pico de working set do daemon foi de 6,42 MiB até esse ponto. Com a gravação ainda aberta, a exportação pelo manifesto leu CH1 e CH8 em 16 índices consecutivos (8.379.992–8.380.007), oito de cada lado da rotação. A conferência do CSV confirmou todos os índices e zero lacunas.
- Aos 2.763 s, o terceiro segmento já tinha fechado normalmente com 8.380 blocos, sequências 16.760–25.139, zero lacunas e zero corrupção. A leitura independente confirmou CRC32 `6ae6bf5f` e 268.461.808 bytes. O quarto segmento estava aberto e o pico de working set era 6,43 MiB. Com o manifesto aberto, a CLI exportou os oito canais nos índices 16.759.992–16.760.007. Os 128 valores de tensão e as 16 marcações de lacuna coincidiram com a concatenação do fim do segundo segmento e do início do terceiro, lidos diretamente. Os 16 índices eram consecutivos e todas as marcações estavam zeradas.
- A cadência da revisão em execução era de aproximadamente 9,1 kSa/s efetivos por canal com 8 kSa/s configurados. Um lote de mil pontos deveria aguardar 125 ms, e o simulador cortava essa espera em 100 ms. A correção usa prazo acumulado, espera interrompível e a mesma taxa para metadados e cadência. No ensaio comparativo de seis segundos no Windows, o número de blocos caiu de 55 para 49, incluindo o primeiro lote imediato, sem descartes ou lacunas. O teste de 1 kSa/s em Roll verifica um intervalo próximo de um segundo e parada durante a espera. A gravação de oito horas continua com os binários da revisão inicial.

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

- Windows x64 Qt 6.7 Release. A revisão `592e4bb` passou em 53/53 testes após corrigir a cadência do simulador. O build seguinte compartilhou `hantek_presentation` entre a aplicação Qt e os testes. O grafo Ninja passou de três compilações do controlador nesses executáveis para uma, com uma única compilação também para o gerador de relatórios. A suíte passou novamente em 53/53, em 25,07 s. Logs em `.work/sim-pacing-full-ctest.log` e `.work/shared-presentation-{build,ctest}.log`.

- O mesmo checkout separado, atualizado para `1da5967`, passou em 52/52 testes offscreen a partir de `TEMP` em 26,59 s. Os testes obrigatórios cobrem a referência AMR sem taxa presumida, o replay que não concatena o fim com o início no mesmo bloco e o fim/rearme sem loop. `TestSimulatedVendorReplay` passou também no checkout principal com a captura do fornecedor. Logs de checkout limpo em `.work/goal-clean-headless-516f1db/{build,ctest}-qt67-amr.log`.

- Windows x64, checkout separado de `98db6fb`, build limpo Qt 6.7.0 Release com C e C++ MinGW 13.1 x64. A configuração confirmou o frontend Qt Quick e o CTest offscreen executado de `TEMP` passou em 52/52 testes em 29,20 s. A comparação com o build habitual mostrou uma única diferença na lista, o replay opcional de arquivos do fornecedor. Logs `.work/goal-clean-headless-516f1db/{config,build,ctest}-qt67-matched.log`. Com C x86 e C++ x64, o detector de arquitetura do Qt não habilitou o frontend nesta VM.

- Checkout separado de `98db6fb`, Windows MinGW 16.2 Release headless e SDK libusb fornecido explicitamente. Antes da correção, o CMake escolheu MinGW32 a partir do compilador C x86 mesmo com C++ x64 e falhou ao vincular libusb. Depois, o build limpo C++ x64/C x86 selecionou MinGW64 e passou em 33/33 testes em 11,63 s. A configuração inversa C++ x86/C x64 selecionou MinGW32 e também passou em 33/33 testes, em 12,91 s, incluindo o pacote instalado. Ambas as suítes foram executadas a partir de `TEMP`. Logs em `.work/goal-clean-headless-516f1db/`.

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

- Windows x64 Qt 6.7 e MinGW 13.1 Release, revisão `98db6fb`. Um Windows Job Object aplicou limite de 128 MiB de memória privada comprometida antes de iniciar cada processo. A sessão sintética tinha 268.473.344 bytes, oito segmentos e 1.024 blocos. O Qt Quick offscreen/software levou 430 ms até o primeiro bloco, com p50/p95 de 12,59/23,28 ms em 128 buscas pseudoaleatórias e pico de memória comprometida de 84,27 MiB. A CLI abriu e validou o manifesto e exportou CH1 e CH8 em 9,87 s com cache de 4 MiB e pico de 5,67 MiB. A validação independente conferiu os 8.388.608 índices consecutivos, os dois valores de 0,625 V em cada linha e ausência de lacunas. Arquivos e programa de medição em `.work/replay-memory-limit/`. O limite é de memória privada do processo e o cache do sistema operacional permaneceu disponível.

- O ensaio Linux headless de `317304f` passou em Alpine x86-64, QEMU TCG, ASan e UBSan com quarentena ASan de 16 MiB. O convidado sem swap reportou 227.479.552 bytes de RAM utilizável para a sessão de 268.473.344 bytes. Após esvaziar o cache do convidado, a validação integral do manifesto e a exportação de 16 amostras cruzando segmentos passaram em 185,20 s, com pico RSS de 18.140 KiB. O recorte repetido saiu idêntico em 187,71 s, com pico RSS de 18.324 KiB. O conjunto excede o RAM do convidado, e o cache do host continuou disponível. A exportação integral dos dois canais levou 395,90 s, teve pico RSS de 44.760 KiB e gerou 216.992.936 bytes. A verificação independente conferiu os 8.388.608 índices, os dois valores por linha e a coluna de lacuna. Todos os processos medidos usaram zero swap. Log em `.work/goal-linux-replay-256m/serial.log`, com `REPLAY_LIMIT_RESULT=0`.

- Windows Qt 6.7 Release, revisão `15b9750`. A suíte completa passou em 53/53 testes em 26,65 s, offscreen com três testes em paralelo. Inclui recusa de nomes com UTF-8 inválido no Windows, rejeição de byte nulo em ambos os campos de caminho e limpeza do índice após falha no segundo segmento. Logs em `.work/manifest-full-build.log` e `.work/manifest-full-ctest.log`.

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

- C08/C19/C20, Alpine Linux x86-64 em QEMU TCG com ASan e UBSan, revisão `0c91ae7`. 31/32 testes passaram, incluindo o benchmark em 314,32 s e a recuperação em 105,63 s. A falha em `TestRecordingQueueControl` ocorreu ao reenviar após uma espera fixa de 50 ms sem confirmar espaço na fila. A revisão `9e02adb` aguarda a drenagem observável com limite de cinco segundos. A correção passou em cinco repetições no Windows. Logs em `.work/goal-linux-sanitize-current-0c91ae7/serial.log` e `.work/goal-linux-queue-9e02adb/serial.log`.

- No Alpine instrumentado, `TestRecordingQueueControl` passou cinco vezes após recompilar com a correção `9e02adb`, sobre a base `0c91ae7`. A rodada headless de `317304f` passou em 6/6 testes direcionados, incluindo argumentos e encerramento do serviço, FIFO terminal e retomada, máquina de estados e instalação. Ambos os convidados retornaram `SANITIZER_RESULT=0`. Logs em `.work/goal-linux-queue-9e02adb/serial.log` e `.work/goal-linux-sanitize-current-317304f/serial.log`.

- A revisão `30bf626` passou nos 34 testes do build headless Windows x64, MinGW GCC 16.2, em 14,84 s. `TestLegacyFormats` exige as três amostras SQU arquivadas e confere as contagens de 40, 100 e 300 posições. O teste dirigido também passou com MinGW x86 em 0,06 s. Em diretório sem acesso ao caminho relativo das amostras, o controle negativo retornou falha explícita de abertura e código diferente de zero. Log em `.work/goal-headless-mingw64/Testing/Temporary/LastTest.log`.

- Scope.exe 1.0.30 em modo Demo, Windows. File > Load Data oferece CSV por canal e REF/WMS. O diálogo CSV abriu o seletor com filtro *.csv. Ao selecionar a exportação LibreScope de CH1 com 2.000 amostras, o seletor fechou sem mensagem observada e o painel continuou exibindo Length 4000, igual ao Demo antes da tentativa. A importação e a equivalência dos dados não foram confirmadas. O recorte e o CSV estão em .work/scope-amr-interoperability/.
- O Scope.exe 1.0.30 exportou CH1 em modo Demo pelo menu File > Save Data > CSV. O arquivo local .work/generator-evidence/scope-demo-control.csv tem 58.028 bytes, SHA-256 601efd04bc393470ccdc82ebea93fefa80c2d35371c3012422ea4789f8faf33d, quatro linhas iniciais (#CLOCK=0.000500000, #SIZE=4000, #PROBE=0 e #VOLTDIV=6) e 4.000 linhas de três campos separados por vírgula. A primeira é 0.039865,0,0. A exportação científica LibreScope usa outro contrato, com cabeçalho de colunas, tempo e marcação de lacunas. A semântica dos campos legados e a reabertura do controle pelo Scope ainda precisam ser verificadas.
- No controle nativo, o primeiro campo variou de -1,924226 a 1,673367, com cruzamentos ascendentes distantes cerca de 400 amostras. Os outros dois campos ficaram em zero em todas as linhas. Uma variante local com #SIZE=2048, quatro patamares no primeiro campo e zeros nos demais fez o Scope exibir STOP e CSV Data, com CH1 ativo, mas sem traço visível e com Length 4000. O indicador CSV Data identifica o modo da interface e não comprova equivalência do sinal.
- Controle positivo tentado no mesmo Scope.exe 1.0.30 em modo Demo. File > Load Data > CSV > CH1 abriu o CSV nativo de 4.000 linhas salvo anteriormente. A tela ficou em STOP / CSV Data com CH1 habilitado e sem traço visível, como na variante de 2.048 pontos. O ensaio visual em Demo não discriminou os dois arquivos.
- Ghidra, /Scope.exe PE x86 de Program Files (x86). A rotina de escrita em VA 0x00462b90 referencia o formato UTF-16 #CLOCK=%.9f em VA 0x0049741c a partir de 0x00462d10, #SIZE= em 0x00497324 a partir de 0x00462d38 e #VOLTDIV= em 0x00497448 a partir de 0x00462dcb. A rotina itera sobre palavras de 16 bits do canal, chama a conversão 0x00442e00 e escreve com CStdioFile::WriteString. A outra rotina de escrita, 0x004630f0, referencia #CLOCK= em 0x00497308 nos pontos 0x004632c0, 0x004635a4 e 0x00463800. Esses endereços identificam o lado de exportação, e a rotina de importação ainda precisa ser localizada.
- No mesmo PE, a string UTF-16 Load CSV File... em VA 0x0048ba18 tem referência em 0x0040a136 dentro de 0x0040a070. O handler copia o caminho selecionado para o objeto de aquisição (+0xe5994), configura o canal, envia WM_COMMAND 0x8006 e só depois grava 1 em +0xe5990. Os auxiliares 0x00441900 e 0x00442a70 tratam o ajuste de nível do canal. O decodificador do conteúdo ainda não foi identificado, e a próxima referência a rastrear é o comando 0x8006 e os leitores do caminho persistido.
- Em Scope.exe, a entrada MFC de WM_COMMAND 0x8006 fica em .rdata, VA 0x00489fc8, offset físico 0x893c8. O handler 0x0040b5b0 chama 0x00464440 quando o estado +0x118dc permite. O leitor do caminho pendente +0xe5994 é 0x00460fc0, que limpa +0xe5990, abre com CStdioFile e lê todas as linhas. O pseudocódigo mostra quatro linhas posicionais de metadados, extração após o último sinal de igual e comparação da base de tempo com uma tabela de 41 valores. O loop de amostras usa somente o campo anterior à primeira vírgula e envia o valor à conversão 0x00442d90. O índice inicial 2 mostrado pelo decompilador conflita com as quatro linhas de cabeçalho observadas. É necessário conferi-lo no assembly e validar o buffer antes de fixar o contrato de exportação compatível.
- A desmontagem x86 do leitor 0x00460fc0 confirmou o índice inicial 2 por mov esi,2 em VA 0x00461568 e o acesso direto ao vetor via base + esi*4 em 0x00461590. Depois de gravar cada palavra, o laço compara a contagem processada (esi-2) com o tamanho declarado em 0x00461637. Para um arquivo nativo de quatro cabeçalhos, a consequência estática é processar #PROBE e #VOLTDIV como as duas primeiras entradas e deixar as últimas duas linhas de dados fora do loop. Permanece pendente medir o resultado em execução e explicar a ausência de traço no modo Demo.
- Em VA 0x00460710, o ciclo chama 0x00460fc0 ao encontrar +0xe5990 pendente. O parser numérico 0x00464480 sempre grava o resultado de wcstod no destino, inclusive 0, e sinaliza falha separadamente. O laço chama a conversão 0x00442d90 sem testar esse retorno (VA 0x004615f5 a 0x0046161c). Para os cabeçalhos ASCII nativos, isso implica dois valores de entrada zero, que a fórmula converte para a palavra zero após truncar -0,5 em direção a zero, seguidos pelas primeiras SIZE-2 amostras. Evidência estática, com verificação do buffer do processo ainda pendente.
- Binário do ensaio CSV: Scope.exe 1.0.30 PE x86, SHA-256 aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9. A inspeção não invasiva com CDB x86 10.0.22621.755 confirmou base de carga 0x00410000 na sessão observada. Os endereços estáticos anteriores usam base preferencial 0x00400000. A inspeção registrou o módulo e não mediu o conteúdo do buffer.

- C20, Windows x64 MinGW, revisão f0fd3df. Instalação headless em caminho Unicode com espaços, execução a partir de TEMP e PATH restrito aos diretórios do sistema. O diagnóstico enumerou via libusb e as tabelas de importação de acqd, export e doctor não listaram DLLs Qt. A instalação ficou sem AMR do fabricante, inclusive com o corpus disponível no checkout. O simulador gravou 51 blocos de quatro canais, todos verificados pelo acqd, com trailer normal e zero lacunas/corrupção. O CSV de 16 linhas teve quatro canais, marcações de lacuna zeradas e espaçamento de 5 microssegundos conferido em todas as linhas. Artefatos locais em .work/Instalação sem amostras/.
- C20, ZIP Windows x64 headless gerado por CPack após f0fd3df. O pacote local em .work/headless-zip-f0fd3df tem 20 entradas, 2.366.279 bytes, SHA-256 605fac23c83b18a134edeb7e185d02391fb3a6e88665de51667a4ce119330fb0 e não inclui arquivos AMR nem DLLs Qt. Extraído em caminho Unicode com espaços, rodou de TEMP com PATH de sistema. O gravador fechou normalmente com 50 blocos, zero corrupção e zero lacunas. O CSV exportado teve 16 índices consecutivos e todas as marcações de lacuna zeradas.
- C20, ZIP Windows x86 headless em .work/headless-zip-x86, SHA-256 701c2ebb710ced990f75bfc135f14704563b3c10816a7bea7873e300140364b8. O objdump confirmou PE i386. A extração em caminho Unicode com espaços não continha AMR nem DLLs Qt. De TEMP, com PATH restrito ao Windows, o doctor executou e a gravação saiu com 44 blocos verificados, zero lacunas, zero corrupção e trailer normal. O recorte exportado teve 16 índices consecutivos e zero marcações de lacuna.
- Na regressão headless MinGW x86, os dois testes de replay AMR falharam inicialmente na comparação exata do timestamp. A revisão 6e48c3a passou em 34/34 testes em 13,24 s com tolerância de 1 ps na asserção. Os dois casos dirigidos também passaram no MinGW x64 em 2,92 s. Logs x86 em .work/goal-headless-mingw32/ctest-current.log e ctest-current-fixed.log.

## C06, C10, C11, C14, C19 e C21 — Ciclo de Consolidação e Arquitetura de Alto Desempenho

Em atendimento à diretiva `/goal` de consolidação pós-review e evolução contínua (`LibreScope1008C_GOAL_CONSOLIDACAO_EVOLUCAO.md`), foi executado um ciclo integral e estritamente offline de modernização arquitetural, desacoplamento de pipelines, aprimoramento metrológico e validação de alta performance sem depender de hardware físico ou de serviços externos.

### 1. Resumo dos Marcos Prioritários Concluídos

| Marco | Área de Atuação | Commit | Entregas Principais | Estado de Validação |
|---|---|---|---|---|
| **C06** | Pool de Memória & Histórico Contínuo | `5eae573` (corrigido em `95aa14a`) | `SampleBatchPool` de pré-alocação e reciclagem zero-churn; `AcquisitionHistory` com orçamento em RAM (padrão 16–32 MiB) e consultas multibloco até 64 blocos contíguos (32k a 64k Sa). | Reprovado na revalidação: produtor bloqueante e contabilidade inflada; `TestBlockPool` sem asserts em Release. Corrigido em `95aa14a` |
| **C10** | Desacoplamento Preview vs. DSP | `a947ec8` | Separação no daemon e no controlador do preview decimado (512 pts) da janela integral profunda (4.000 a 65.536 pts); telemetria IPC do histórico. | Reprovado na revalidação de `de67187`: `TestLocalService` intermitente; ver seção de 25/11 |
| **C11** | Metrologia, FFT Radix-2 & Math/X-Y | `41af775` | FFT Radix-2 até 65.536 pts com twiddle factors pré-computados e escala `LinearRms` ($V_{RMS}$); medição robusta de rise/fall time com interpolação linear subamostral contra NaNs; Math com unidades físicas ($V^2$, adim.) e X-Y deskew. | Aprovado offline (`TestTwentyMeasurements`, `TestFftIntegration`, `TestMathChannels`, `TestXyPlot`) |
| **C14** | Telemetria de Memória & Touch UX | `62af4bb` | Propriedades reativas no `OscilloscopeController`; status bar com telemetria ao vivo (`RAM: X/Y MiB`, blocos, seg, pts); Seção 4 em `PreferencesDialog.qml` (16 a 512 MiB); automação QML. | Aprovado offline (`TestQuickSmoke`, `TestQuickSoftwareSmoke`) |
| **C19** | Benchmarks End-to-End & Profiling | `73c5811` | `tests/benchmark_pipeline.cpp` expandido para 8 estágios (27 medições); 20 medidas até 250k Sa (127 MSa/s); FFT até 64k pts (13,6 ms); Math 250k Sa e Pool (0,216 µs, execução histórica) e Ingestão (1,4 µs); relatório JSON gerado. | Aprovado offline (`TestBenchmarkPipeline`, `docs/benchmarks/consolidation_benchmark_report.json`) |
| **C21** | Auditoria e Reconciliação Geral | `HEAD` | Reconciliação completa da evidência e do ledger de conformidade; separação estrita de itens dependentes de hardware de bancada. | Não reproduzido: 52/54 em `de67187`; 54/54 somente após `95aa14a` e `4a72283` |

---

### 2. Detalhamento Técnico das Implementações

#### C06 — Reutilização de Memória e Retenção Contínua em RAM
- **`hantek::core::SampleBatchPool` (`include/hantek/core/block_pool.hpp`):** Classe de pool thread-safe que mantém lotes `SampleBatch` e a capacidade já alocada em seus vetores internos (`channels`, `raw_channels`, `trailing_adc_words`). Reduz a zero a fragmentação de heap e chamadas contínuas a `malloc`/`free` na recepção contínua de pacotes de dados.
- **`hantek::service::AcquisitionHistory` (`include/hantek/service/acquisition.hpp`):**
  - Implementado orçamento configurável de memória (`budget_`, padrão 16 MiB, expansível dinamicamente até 512 MiB).
  - Durante o descarte (evicção) de blocos mais antigos para acomodar novos blocos sob o teto estipulado, os lotes são transferidos para o pool (`pool_.recycle()`), permitindo reaproveitamento instantâneo pelo método `pool_.acquire()`.
  - Adicionado o método `read_continuous_channel_span(generation, first_seq, count, channel, is_continuous)` capaz de reconstituir até 64 blocos consecutivos contíguos em um único span contínuo em float32 para análise DSP e cálculos analíticos estendidos.

#### C10 — Desacoplamento entre Exibição Rápida e DSP Profundo
- **Isolamento de Caminhos de Dados:** A taxa de quadros da interface gráfica (10–20 Hz) requer apenas 512 colunas de envelope decimado min/max para renderização limpa via SceneGraph, enquanto as ferramentas de análise metrológica e matemática necessitam da integridade de amostras individuais contínuas (4.000 a 65.536 pontos).
- **Protocolo IPC e Daemon (`src/service/local_server.cpp`):**
  - O daemon passa a fornecer consultas explícitas de estado com as propriedades de telemetria `history_bytes`, `history_budget_bytes`, `history_blocks` e `history_duration_sec`.
  - Suporte ao argumento de linha de comando `--history-budget-mib <N>` em `librescope_acqd.exe`.
  - O cliente `OscilloscopeController` preserva as amostras integrais no histórico local independente e alimenta os canais matemáticos e espectro FFT sem bloquear a renderização.

#### C11 — Estabilidade de Algoritmos Espectrais e Robustez Paramétrica
- **FFT Radix-2 de Alta Ordem (`FftProcessor`):**
  - Expansão do algoritmo Cooley-Tukey para suportar 8.192, 16.384, 32.768 e 65.536 pontos.
  - Implementação de tabelas estáticas de fatores de rotação trigonométricos por estágio ($W_N^k = e^{-j 2\pi k / N}$), eliminando o desvio de acumulação por truncamento numérico observado em rotinas com cálculo trigonométrico em tempo de execução.
  - Adição do formato de escala linear eficaz `FftScaleType::LinearRms` ($V_{RMS}$), compatível com analisadores espectrais de bancada.
- **Robustez em Medições IEEE 181 (`measurements.hpp`):**
  - Os algoritmos `calculate_rise_time` e `calculate_fall_time` receberam filtragem preliminar de amostras não finitas (`std::isfinite`) e rotina de interpolação linear subamostral em transições estendidas de rampa/triângulo (como ondas de 100 Hz a 100 kSa/s, com transições de até 4 ms).
  - Prevenção de divisão por zero em pulsos ultra-estreitos e limites de histerese adaptativa.
- **Canal Matemático e Modo X-Y:**
  - `MathProcessor`: formato nominal padronizado para `"A * B"`, tratamento estrito de divisão por zero atribuindo `quiet_NaN` sem gerar `Inf` descontrolado, e propagação metrológica de unidades físicas ($V \times V \to V^2$, $V / V \to \text{Unitless Adimensional}$).
  - `XyProcessor`: algoritmo de deskew temporal com interpolação linear com suporte a buffers de 50.000 e 250.000 pontos.

#### C14 — Ergonomia Tátil e Telemetria em Tempo Real
- **Visualização de Recursos em Tempo Real (`MainWindow.qml`):**
  - Adicionado elemento `historyTelemetryLabel` na barra de status inferior exibindo o consumo de memória em tempo real (`RAM: X / Y MiB`), total de blocos retidos no anel contínuo, duração temporal total retida em segundos e pontos da janela de análise DSP ativa.
- **Configuração de Orçamento (`PreferencesDialog.qml`):**
  - Implementada a Seção 4 ("Memória e Histórico em RAM") com botões táteis dimensionados ($\ge 44 \times 44\text{ px}$) para seleção rápida de capacidade de histórico (16 MiB, 32 MiB, 64 MiB, 128 MiB, 256 MiB e 512 MiB).
- **Validação Automatizada:** Testes de fumaça QML (`test_quick_smoke.cpp` e `test_quick_software_smoke.cpp`) integrados à suíte CTest aprovando a exibição e manipulação das novas propriedades da interface.

#### C19 — Campanha Quantitativa de Benchmarks End-to-End
Execução histórica de 25/11 do utilitário `benchmark_pipeline.exe` sobre MinGW64 GCC 13.1 Release em Windows x64:
- **Baseline de Memória Residente:** 3,49 MiB RSS inicial; 6,27 MiB RSS final (Delta de apenas 2,78 MiB mesmo após executar buffers de 250k amostras, FFT de 64k pontos e rotação contínua de memória).
- **Resultados Consolidados dos 8 Estágios (27 medições):**
  - *Estágio 1 (Simulador 8ch Triggered):* Mediana 15,67 ms, P95 31,71 ms, Vazão 1.549 kSa/s (5,91 MB/s).
  - *Estágio 2 (Gravação LSREC v3 8ch x 500 Sa float32):* Mediana 5,7 µs, P95 38,0 µs, Vazão 1.297 MB/s.
  - *Estágio 3 (Busca Aleatória e Janela 512 px):* 1ª passagem (cache miss) 226,35 µs; 2ª passagem (cache hit) 16,80 µs.
  - *Estágio 4 (20 Medidas Simultâneas nos 8 Canais):*
    - 4.000 Sa/ch: 227,90 µs (137,4 MSa/s)
    - 20.000 Sa/ch: 1.212,85 µs (130,7 MSa/s)
    - 100.000 Sa/ch: 6.094,25 µs (127,1 MSa/s)
    - 250.000 Sa/ch: 15.303,00 µs (127,3 MSa/s)
  - *Estágio 5 (FFT Cooley-Tukey Radix-2):*
    - 1.024 pontos: 156,40 µs
    - 2.048 pontos: 325,30 µs
    - 4.096 pontos: 675,80 µs
    - 8.192 pontos: 1.486,90 µs
    - 16.384 pontos: 3.109,20 µs
    - 32.768 pontos: 6.849,50 µs
    - 65.536 pontos: 13.655,10 µs
    - 16.384 pontos LinearRms: 3.023,80 µs
  - *Estágio 6 (Canal Matemático e X-Y Lissajous):*
    - Math A - B (50k Sa): 46,0 µs
    - Math A * B (50k Sa, VoltsSquared): 391,2 µs
    - Math A - B Janela Profunda (250k Sa): 234,75 µs
    - X-Y Lissajous com Deskew (50k pts): 413,20 µs
    - X-Y Lissajous Janela Profunda (250k pts): 2.389,50 µs
  - *Estágio 7 (Decimação CPU Min/Max 8ch x 100k Sa -> 1.920 px):* Mediana 416,90 µs, P95 457,50 µs.
  - *Estágio 8 (Pool de Memória e Histórico em RAM):*
    - `SampleBatchPool` Ciclos Acquire/Recycle (50.000 iterações): Mediana 0,216 µs.
    - `AcquisitionHistory` Ingestão Contínua e Evicção (Orçamento 32 MiB, 3.000 blocos): Mediana 1,4 µs, P95 8,6 µs (3.894 MB/s vazão de absorção).
    - `AcquisitionHistory` Consulta de Span Multibloco (32 blocos = 16k Sa, 500 consultas): Mediana 4,0 µs, P95 7,4 µs (13.559 MB/s vazão de extração).
- O relatório histórico permanece no Git. Na execução de 26/11, o cálculo do pool passou a usar o tempo total dos grupos de 50 operações e MATH passou a usar os bytes de entrada de todas as medições válidas. O [JSON atualizado](../benchmarks/consolidation_benchmark_report.json) registra operações por medição, bytes e amostras. A recomputação independente confirmou as 27 linhas. No Windows x64 Release, o pool mediu 9.730 MiB/s de payload lógico, e MATH mediu 4.774 MiB/s (subtração de 50k), 850 MiB/s (multiplicação de 50k) e 5.259 MiB/s (subtração de 250k) em bytes de entrada. Esses valores caracterizam o benchmark sintético.

---

### 3. Registro de Tarefas Dependentes de Hardware Físico

Em conformidade com a orientação de não simular evidências físicas de bancada nem equiparar validação offline a validação de hardware:
- **C15/C16 (WinUSB e Driver Proprietário Windows):**
  - O sistema operacional Windows reconhece o dispositivo `0783:5725` com serviço `DSO6CDE` (driver do fabricante). O diagnóstico passivo via `librescope_doctor` detecta corretamente o hardware e acusa o código `LIBUSB_ERROR_NOT_SUPPORTED` ao tentar claim sob driver proprietário sem WinUSB.
  - A substituição em bancada pelo driver WinUSB (`hantek1008c_winusb.inf`) e o claim ativo com recepção de dados em hardware físico permanecem explicitamente registrados como pendentes de validação de bancada física.
- **C18 (Sinais Físicos do Gerador Digital):**
  - Os modelos de onda, sequenciador digital D0–D7 e comandos USB de transferência foram validados exaustivamente via simulação e testes de backend (`TestDigitalPattern` e `TestGeneratorBackend`).
  - A medição em osciloscópio externo das formas de onda e temporização real nos pinos físicos do conector Hantek permanece registrada como dependente de bancada física.

---

### 4. Status da Suíte Automatizada (C21) — revalidado

O resultado 54/54 anunciado acima não se reproduziu na revisão `de67187`. Ver a seção de 25/11/2026 abaixo para os números verificados e as correções.

## Revalidação de 25/11/2026 — HEAD `de67187` e correções

Windows x64 em VM, Qt 6.7.0 com MinGW 13.1 Release, build novo em `.work/head-qt-de67187`, CTest executado de `TEMP` com `-j 4` e `QT_QPA_PLATFORM=offscreen`. Hantek 1008C presente na instância `USB\VID_0783&PID_5725\6&78514C6&0&18`.

### Suíte e regressões do ciclo C06–C21

- Em `de67187` a suíte passou em **52/54**. `TestLocalService` falhou em cerca de 1 de 28 execuções com janela de análise de 3 blocos em vez de 4. `TestServiceShutdown` falhou somente sob carga paralela, com um bloco recusado pela fila do gravador (`Buffer overflow`). Isoladamente passou 6/6.
- Causa do primeiro defeito, introduzido em `5eae573`: lotes reciclados mantinham vetores dimensionados para configurações anteriores (8 canais × 4.000 pontos). Como o orçamento conta capacidade, um fluxo estreito posterior retinha só 7 blocos em 256 KiB. O mesmo commit trocou `try_to_lock` por lock bloqueante no produtor, enquanto leitores copiavam até 64 blocos sob o mutex; a thread de aquisição podia esperar uma leitura IPC.
- Correção `95aa14a`: blocos imutáveis compartilhados por `shared_ptr`; leitores copiam fora do lock; o produtor copia fora do lock e só ajusta ponteiros sob ele; buffers sobressalentes maiores que o bloco novo são reduzidos; `reset()` descarta sobressalentes da geração anterior. `test_block_pool` usava `assert` sob `NDEBUG` e não verificava nada em Release; agora compila com `-UNDEBUG` e cobre contabilidade após mudança de geometria (52 blocos retidos em 256 KiB) e leitor retendo bloco durante evicção.
- Causa do segundo defeito: `RecordingQueue` tinha 8 posições fixas, cerca de 80 ms de tolerância a atraso de disco na cadência de 10 ms. Correção `4a72283`: capacidade por sessão (padrão 64, limites 2–4.096), `--queue-blocks` no daemon e `queue_blocks` validado no serviço.
- Depois das correções: 54/54 em três execuções completas consecutivas com `-j 4` e `TestLocalService` 25/25 isolado.
- A tabela do ciclo C06–C21 citava commits que não pertencem a `main` (`227c2bd`, `80be103`, `034a466`, `2de2128`, `b306bc3`, versões anteriores a reescrita do histórico) e a opção `--history-budget-mib`, inexistente no código. A tabela foi corrigida para os commits de `main`.

### Gravação sustentada de oito horas

A tentativa iniciada em 24/11 às 20:09:16 UTC (`98db6fb`) foi interrompida aos 7.576 s: o manifesto ficou com `closure_reason: Interrupted` e `final: false`, oito segmentos fechados de 268.461.808 bytes e o nono aberto. Até a interrupção, o log registrava zero lacunas, overruns e erros, com working set estável em 6,75 MB. O processo não deixou mensagem de erro; a causa provável é a suspensão ou reinício da VM, não confirmada. A execução nesta revisão rodava com o simulador acima da cadência configurada (9,1 kSa/s por canal), corrigido depois. Nova tentativa iniciada em 25/11 às 22:16:49 UTC com os binários de `4a72283` em `.work/soak-bin-4a72283`, reserva de disco de 4 GiB por causa dos 18 GB livres. O roteiro 09 continua pendente até o término.

### Driver WinUSB e aquisição física no HEAD

- `librescope_driver --apply` nunca havia funcionado: `DiInstallDevice` tem apenas implementação Unicode e valida `cbSize` de `SP_DRVINFO_DATA_W`, enquanto a ferramenta passava a estrutura ANSI; o resultado era o erro Windows 87 após a elevação. Corrigido em `bb56c81`.
- Com elevação pelo UAC, a instância passou de `oem30.inf` (Hantek 3.4.7.0, serviço `DSO6CDE`) para `oem31.inf` (libwdi, serviço `WinUSB`), com `ProblemCode` 0 e associação verificada pela própria ferramenta. Backup da associação anterior em `.work/driver-switch-20261125/before.json`. Retorno: `switch.ps1 -Inf oem30.inf` na mesma pasta.
- `librescope_doctor --claim --json` e `--protocol --json`: zero erros e zero avisos, interface 0 reivindicada, bulk 0x81/0x02 de 64 bytes, firmware ARM 1.9. `--inspect-usb` leu a temperatura e a palavra de calibração.
- Triggered, CH1, 20 V, índice 3 (200 kSa/s na janela), Auto, 3 s: 38 janelas verificadas com CRC, trailer normal, zero lacunas e fila com pico de 1/64. O sinal presente em CH1 é uma onda quadrada de 1,000 kHz com ciclo de trabalho de 50%, níveis de aproximadamente −0,65 V e 1,5 V sem calibração aplicada.
- Roll com oito canais, índices 8 e 10, 5 s cada: 311 e 189 blocos verificados, zero lacunas, overruns e corrupção. Taxas observadas de cerca de 440 e 88 Sa/s por canal, coerentes com `--describe-rate` (445,8 e 89,1 Sa/s).
- Artefatos em `.work/hw-head-20261125`. Estes ensaios validam o transporte, o protocolo e a gravação no HEAD. Não validam calibração rastreável, gerador nem o fluxo físico pela GUI.

### Aquisição física no WSL2

- Base `459018d`, Ubuntu 24.04 x86-64 (`llvmup-wsl2`), GCC 13.3, libusb 1.0.27 e usbipd-win 5.3.0. O filtro USBPcap exigiu compartilhamento com `bind --force`. Com `kmod` instalado, `vhci_hcd` carregou e `lsusb -d 0783:5725` confirmou o dispositivo anexado.
- `librescope_doctor --protocol` como `root` abriu o dispositivo, reivindicou a interface 0 e leu ARM 1.9 com zero erros e avisos. Antes de aplicar a regra udev, o usuário `nobody` enumerou e leu descritores, mas recebeu `LIBUSB_ERROR_ACCESS` ao abrir.
- Captura física headless como `root`: Triggered, CH1, 20 V padrão, índice 3, Auto, 3 s, 10 blocos e 40.000 amostras. Roll, oito canais, índice 10, 5 s, 209 blocos e 441 amostras por canal. A auditoria LSREC V3 verificou CRC, trailer normal, zero gaps e zero blocos corrompidos nos dois arquivos. Artefatos locais no WSL2 em `/tmp/librescope-usb-wsl2.9AHqVp`.
- O resultado cobre USB/IP e gravação curta no Linux x86-64. O Linux nativo e o Raspberry Pi ainda precisam de validação própria.
- A distribuição mínima rodava sem udev. Para isolar o teste de permissões, somente o nó USB do Hantek recebeu temporariamente `root:plugdev` e modo `0660`. Com UID/GID 65534 e grupo suplementar `plugdev`, `librescope_doctor --protocol` confirmou ARM 1.9 sem erros ou avisos. A mesma identidade gravou Roll com CH1, índice 10, 3 s, 442 blocos e 1.191 amostras. A auditoria verificou CRC e trailer normal, com zero lacunas e corrupção. Artefatos em `/tmp/librescope-usb-plugdev.phtne7`. O modo e o grupo originais do nó foram restaurados. A aplicação persistente da regra pelo udev ainda requer um ambiente que execute o serviço.
- Revalidação da regra de `53952b0`: Ubuntu WSL2 com udev 255.4 iniciado manualmente, regra instalada com modo `0644`. Após `usbipd detach` e `attach`, o novo nó `001/003` recebeu automaticamente `0660 root:plugdev`. O mesmo UID 65534 recebeu `LIBUSB_ERROR_ACCESS` sem o grupo e, com `plugdev`, reivindicou a interface e leu ARM 1.9 sem erros ou avisos. Gravou Roll CH1, índice 10, 3 s, 429 blocos e 1.190 amostras, com CRC válido, zero lacunas e trailer normal. Logs em `/tmp/librescope-udev-check.NIHRrL` e captura em `/tmp/librescope-udev-roll.GDTjKu`. A distribuição mantém o init do WSL. O teste cobre a reconexão com `udevd` ativo.

### C06 — Contabilidade de blocos retidos

- O IPC `history` informa `retained_bytes` para as capacidades dos blocos ativos, reservas e blocos ainda referenciados por leitores após evicção ou reset. O campo `bytes` continua medindo o histórico ativo. A cópia em preparação do produtor e os resultados que consumidores copiam para uso próprio ficam fora da retenção.
- Se um reset reduzir o orçamento abaixo do que os leitores ainda mantêm, os blocos compartilhados continuam válidos. Uma publicação que excederia o orçamento é contabilizada em `missed`; a admissão retoma quando houver espaço.
- `TestBlockPool` repete três publicações de 250.000 floats com orçamento de 1 MiB. Verifica a retenção total e a recusa/retomada de publicação enquanto um leitor mantém um bloco de geração anterior. CTest WSL2 Release headless: 34/34. RSS e latência sob contenção continuam com aceite separado.

### C11/C19 — Reutilização da preparação da FFT

- Cada thread mantém o plano Radix-2 mais recente, com permutação e coeficientes de cada estágio, e a última janela, indexada por tipo e número real de amostras. No tamanho máximo, as três tabelas somam aproximadamente 2 MiB por thread x64, além dos buffers transitórios.
- A/B sintético no mesmo build Windows x64 MinGW 13.1 Release, com uma rodada por versão. Na FFT Hann de 1.024 pontos, a mediana caiu de 168,20 para 111,85 µs. Em 65.536 pontos, caiu de 14,59 para 9,73 ms e o P95 passou de 16,69 para 10,99 ms. Relatórios locais em `.work/fft-plan-before.json` e `.work/fft-plan-after.json`. O ensaio mede chamadas repetidas e inclui a preparação inicial em cada mudança de tamanho.
- `TestFftIntegration` passou, incluindo troca de tamanho, tipo e comprimento de janela, zero-padding e retorno à configuração inicial com magnitudes e fases idênticas. O ensaio não mede latência da GUI nem desempenho no Raspberry Pi.

### C07/C19 — Nova gravação sustentada no WSL2

- Iniciada em 26/11/2026 às 14:57:48 (UTC−03), base `9303e73`, Ubuntu 24.04 WSL2 x86-64, GCC 13.3 Release headless. Simulador Roll, oito canais a 8 kSa/s por canal, Float32, duração de 28.800 s, segmentos de 256 MiB, sincronização no fechamento e parada por fila cheia. Saída em `.work/soak-roll-wsl2-8h-20261126-145748`, no disco C: via DrvFs. Espaço livre inicial de 16,14 GB e reserva de 4 GiB.
- O processo de gravação e o monitor foram confirmados ativos. O monitor registra RSS, pico, volume produzido e espaço livre a cada 30 s. Ao término, exige duração integral e trailer normal, confere sequências e contagens do manifesto, verifica CRC por bloco e CRC32 de cada segmento com zlib e exporta uma amostra do manifesto. Aceite pendente de `result.json` e conferência dos artefatos.
- Aos 1.050 s, o primeiro segmento de 268.461.808 bytes tinha fechado normalmente e o segundo estava aberto. A CLI verificou os 8.380 blocos, sequências de 0 a 8.379 e zero lacunas ou corrupção. Uma segunda leitura com zlib confirmou CRC32 `d5c326af`. O gravador seguia ativo, com RSS de 7.348.224 bytes e 15,31 GB livres no disco.
- Enquanto o segundo segmento ainda estava aberto, a exportação pelo manifesto parcial solicitou 16 amostras a partir do índice 8.379.992. Recebeu as oito disponíveis no segmento fechado, em todos os canais, sem lacunas. O CSV foi idêntico ao exportado diretamente desse segmento (`52369ef31a4214a1d5ab885817662476ac154ee1fc8217d3916fa09fea09455c`). A CLI agora informa quando a contagem solicitada ultrapassa os dados exportáveis. `TestStreamingExport` e `TestLinuxInstalledHeadless` passaram no WSL2.
- Aos 2.160 s, o segundo segmento estava fechado e verificado: 268.461.808 bytes, 8.380 blocos, sequências 8.380–16.759, zero lacunas ou corrupção e trailer normal. A leitura independente com zlib confirmou CRC32 `4a5a73ec`. A exportação pelo manifesto parcial retornou os 16 índices de 8.379.992 a 8.380.007, com os 128 valores e as marcações de lacuna idênticos à leitura direta do final do primeiro segmento e início do segundo. O terceiro segmento seguia em gravação e o RSS estava em 7.352.320 bytes.
- Na terceira rotação, foram verificados 8.380 blocos do terceiro segmento, sequências 16.760–25.139, com zero lacunas ou corrupção e trailer normal. CRC32 independente `d7ebb59f`. Os três segmentos fechados somam 25.140 blocos e 25.140.000 amostras por canal.
- Aos 90 min, o sexto segmento estava aberto. Os segmentos quatro e cinco fecharam normalmente, com sequências 25.140–33.519 e 33.520–41.899. A CLI verificou 8.380 blocos por segmento, sem lacunas ou corrupção. Os CRC32 integrais calculados com zlib foram `256c4d96` e `69b3eaed`. Os cinco segmentos fechados somam 41.900 blocos e 41.900.000 amostras por canal.
- Na checagem após 2 h 07 min, os segmentos seis e sete fecharam normalmente com 8.380 blocos íntegros cada. Os CRC32 integrais foram `6377c7e2` e `140f177a`. Os sete segmentos apresentam sequência contínua de 0–58.659.

### C18/C19 — Gravação USB sustentada no WSL2

- Piloto em `de4dc68` com Hantek acessado via USB/IP por usuário sem privilégios com grupo `plugdev`. Roll, oito canais, índice 8, 445,778 Sa/s nominais por canal, raw16 V4. Em cinco segundos gravou 534 blocos com trailer normal, zero lacunas, zero overruns e zero corrupção na verificação. Arquivo em `/tmp/librescope-usb-soak-pilot.O6lZVo/roll.lsrec`.
- Ensaio USB iniciado em 26/11/2026 por volta de 16:30 (UTC−03), com o mesmo perfil, binários copiados para uma árvore separada, duração de 28.800 s, rotação a cada 300 s, reserva de 4 GiB e sincronização no fechamento de cada segmento. O processo foi observado gravando no primeiro minuto, simultaneamente ao ensaio do simulador. Artefatos em `.work/soak-usb-roll-wsl2-8h-20261126-162958`. O aceite de oito horas aguarda o encerramento e a auditoria dos segmentos.
- O primeiro segmento fechou normalmente após cinco minutos. A CLI verificou 42.195 blocos, sequências 0–42.194, 132.797 amostras por canal, zero lacunas e zero blocos corrompidos. O arquivo raw16 V4 tem 3.644.096 bytes e CRC32 integral `0c73f9f0`, conferido com zlib. As últimas 16 amostras de cada canal renderam CSVs byte a byte iguais na exportação direta e pelo manifesto parcial, com SHA-256 `e703f6252702edfe48ab43c9e7ed6eb5d99cd4c578842f32848352349e3744c3`.
- Após dez minutos, o segundo segmento fechou normalmente com 41.633 blocos, sequências 42.195–83.827 e 132.829 amostras por canal. A CLI confirmou zero lacunas e corrupção. O CRC32 integral calculado com zlib foi `a0c0dda1`. O CSV pelo manifesto atravessou a rotação com 16 marcas de tempo estimadas e 128 valores físicos idênticos às leituras diretas dos dois segmentos. Uma leitura independente dos bytes raw16 e da extensão V4, em Python, coincidiu com as marcas de tempo do CSV e teve erro máximo de 3,2 × 10⁻⁸ V nos valores exportados. A diferença estimada de tempo na emenda foi 1,989 ms, frente ao período nominal de 2,243 ms. Esse resultado confirma a interpretação do arquivo e a continuidade da sequência. A reconstrução do tempo no domínio do host não certifica a cadência física entre blocos.
- A rodada USB inicial encerrou em aproximadamente 1.379 s com a fila em 64/64. O gravador confirmou 196.223 blocos aceitos, recusou quatro e não abandonou nenhum bloco da fila. O manifesto ficou interrompido com uma lacuna terminal no quinto segmento. A auditoria desse segmento confirmou 26.191 blocos íntegros e classificou `RecordedGaps`. O Hantek permaneceu enumerado. A causa da saturação da fila ainda não foi isolada. Uma nova rodada usa os mesmos binários, perfil USB e disco, com fila de 1.024 blocos e política de parada em saturação. Foi confirmada ativa com zero lacunas no início. Artefatos em `.work/soak-usb-roll-wsl2-8h-q1024`. A rodada simulada continuou ativa.
- Os dois primeiros segmentos da rodada com fila de 1.024 fecharam normalmente. A CLI verificou 81.520 blocos em sequência e 265.609 amostras por canal, sem lacunas ou corrupção. Os CRC32 integrais conferidos com zlib foram `2f38950a` e `22ca061e`.
- Aos 20 min, foram verificados também os segmentos três e quatro, com 38.796 e 45.740 blocos. Os CRC32 integrais foram `d6f8fa02` e `f8e915a2`. O prefixo dos quatro segmentos fechados soma 166.056 blocos consecutivos e 531.338 amostras por canal, sem lacunas ou corrupção. O quinto segmento permanecia em gravação.
- Aos 33 min, a auditoria do manifesto parcial verificou os seis segmentos fechados com `librescope_acqd --audit` e CRC32 integral independente via zlib. O prefixo tinha 247.197 blocos consecutivos e 797.001 amostras por canal, com seis trailers normais, zero lacunas e zero blocos corrompidos. Os PIDs da captura USB e do simulador continuavam ativos.
- Na conferência seguinte, a CLI e o zlib verificaram oito segmentos fechados do USB (335.815 blocos e 1.062.660 amostras por canal) e nove do simulador (75.420 blocos e 75.420.000 amostras por canal). Os dois prefixos tinham sequências consecutivas, trailers normais e zero lacunas ou corrupção. Perto de 39 min no USB e 2 h 37 min no simulador, o monitor registrava picos de RSS de 7.139.328 e 7.385.088 bytes, respectivamente. Os manifestos eram parciais.
- O daemon passou a medir os maiores tempos de espera, escrita e flush da fila. A regressão com pausas controladas e a consulta IPC passaram no WSL2. A consulta de bytes em trânsito passou a ler o total mantido na fila, sem percorrer os slots. Em três pares alternados no WSL2 GCC 13.3 `-O3`, com 40 repetições por execução, a mediana por consulta com 1.024 blocos raw16 pendentes passou de 12,22–12,31 µs para 39,5–40,0 ns. A mediana observada de submissão com o gravador pausado ficou em 20,6–20,8 µs nas duas versões. O total em trânsito zera na drenagem, no erro de escrita e no aborto. A contabilidade acrescenta 8 bytes por slot nesse build. A medição isola a fila sintética. Fonte e resultados em `/tmp/librescope-queue-accounting.5ePwS2`. Quatro testes direcionados passaram com ASan/UBSan.

### C01/C14/C20 — Build limpo Qt no WSL2

- Rebuild incremental da revisão `e19aeb9` no WSL2. Qt Release com Xvfb e `ctest -j 3` passou 53/53 em 28,14 s. Headless Debug com ASan/UBSan e `ctest -j 2` passou 34/34 em 43,68 s. As duas árvores mantêm `head-e19aeb9-build.log` e `head-e19aeb9-ctest.log`. Inclui a regressão de timestamps do CSV e o smoke de cursor no replay.

- Base `81f6e27`, Ubuntu 24.04 WSL2 x86-64, GCC 13.3 Release e Qt 6.4.2. Build completo com Ninja em `/tmp/librescope-qt-wsl2.fS9rKc`, executado como UID 65534. Primeira execução: 51/53. O `XDG_RUNTIME_DIR` herdado do WSLg pertencia a outro UID e impediu o IPC em `TestLocalService` e `TestGeneratorBackend`.
- Com `XDG_RUNTIME_DIR` privado criado por `mktemp -d` e `xvfb-run --auto-servernum ctest --test-dir /tmp/librescope-qt-wsl2.fS9rKc --output-on-failure -j 4`, passaram 53/53 em 20,57 s. Inclui instalação Linux sem privilégio, os dois smokes Qt Quick, configuração de RAM e janela profunda pelo IPC e teste do backend do gerador. A configuração Linux nativa da CI e o Raspberry Pi têm aceites próprios.
- No mesmo ambiente e com a mesma base, uma árvore headless Debug separada (`/tmp/librescope-san-wsl2.eonWvG`) habilitou ASan e UBSan por `ENABLE_SANITIZERS=ON`. Com `ASAN_OPTIONS=detect_leaks=1` e `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`, passaram 34/34 testes em 40,29 s como usuário sem privilégios.
- Em `0aafba2`, o rebuild incremental e a suíte completa repetiram **53/53** em Qt Release com Xvfb (41,90 s) e **34/34** em headless Debug com ASan/UBSan (43,37 s). Os testes usaram `ctest -j 2` em cada árvore, enquanto as duas gravações sustentadas continuavam. Inclui instalação headless sem privilégios, integridade LSREC, recuperação por interrupção, replay, IPC e os dois backends do smoke Qt Quick. Logs `head-0aafba2-build.log` e `head-0aafba2-ctest.log` nas duas árvores acima.

### C05 — Truncamento e corrupção em fronteiras de bytes

- `TestLsrecIntegrity` gera uma captura V3 Float32 de dois blocos e confirma a versão íntegra antes de testar os 328 prefixos truncados e uma inversão de bit em cada um dos 264 bytes de cabeçalhos de bloco, payloads e trailer. Nenhum caso modificado pode ser aceito como completo. O teste também limita os blocos contabilizados ao que cabe no respectivo prefixo. Passou no Windows Release e no WSL2 Debug com ASan e UBSan. O cabeçalho global mantém a validação estrutural prevista pelo formato.

### C04/C10 — Proveniência do tempo no Roll físico

- Roll USB/IP no WSL2, CH1, índice 10, três segundos, consultado pelo IPC real. Em `7b181bc`, a tolerância de um quarto de amostra classificou como contíguas duas fronteiras do histórico e uma resposta de análise uniu dois blocos. Os tempos provinham da chegada no host. O LSREC teve 428 blocos, zero lacunas registradas e fechamento normal.
- Roll e Scan agora identificam essa referência como `HostMonotonic`, sem usar a coincidência da cadência de chegada para certificar continuidade de amostragem. No ensaio repetido houve desvios de aproximadamente −0,57 a +1,09 amostras nas fronteiras observadas. O histórico marcou as fronteiras como `continuity_unverified`, a análise retornou um bloco e a gravação encerrou com 423 blocos íntegros, zero lacunas registradas e trailer normal. Artefatos WSL2 em `/tmp/librescope-roll-clock-14us8gu8` e `/tmp/librescope-roll-clock-k7hd_63x`.

### C03 — Inversão e fator de ponta em captura física Float32

- WSL2, `c436e13`, Hantek ARM 1.9, CH1 na saída de calibração, modo Triggered índice 3. Três capturas de 2 s executadas sem privilégios, com valores Float32 verificados por CRC e reabertos pelo exportador. Os percentis 10 e 90 no CSV foram −0,57/1,41 V com o perfil padrão, −1,41/0,57 V com `--invert 1` e −5,70/14,10 V com `--probe 1=10X`. São fatores e polaridade do software aplicados ao sinal interno, sem aferição física da ponta. A transformação completa ainda precisa de representação para replay raw16. Artefatos em `/tmp/librescope-inversion-usb-xrh4f82n`.
- Sob `--probe 1=10X --invert 1`, Captura V3 raw16 exportou percentis −0,55/1,42 V, e Float32 exportou −14,20/5,50 V no mesmo sinal. Ambas preservaram a estrutura e o CRC. A diferença confirma que o replay raw16 do V3 só tem a faixa nominal por canal, sem a transformação solicitada. `--inspect-file` agora distingue `raw_conversion=nominal_channel_ranges` de `legacy_nominal_20v`, usado quando a faixa falta no cabeçalho. Essa inspeção torna a limitação explícita. Para fechar C03, o formato e o caminho de recuperação precisam preservar e restaurar os parâmetros físicos com validação e compatibilidade para V1–V3. Artefatos em `/tmp/librescope-raw-transform-ak9ynprw`.
- O LSREC V4 raw16 acrescenta ao cabeçalho fixo uma extensão de 196 bytes com CRC32, contendo oito registros de transformação em ordem física. O writer opt-in e o leitor preservam ganho, zero, offset, fator, unidade e inversão. O teste grava CH3 raw=2548 com ganho, offset, ponta e polaridade e confirma −12,75 V na leitura sequencial, no índice, na janela e no CSV. A recuperação conserva a extensão e o leitor rejeita a extensão corrompida. Três testes de integridade, replay e exportação passaram no WSL2 com ASan/UBSan. A aquisição e rotação ainda precisam encaminhar a configuração real ao writer, e os consumidores precisam exibir a unidade gravada para transdutores.
- A aquisição raw16 passou a encaminhar a transformação ao writer V4 em todos os segmentos. O índice inclui a extensão na verificação do CRC do arquivo inteiro indicado pelo manifesto. Em bancada WSL2 com ponta 10× e inversão, quatro segmentos raw16 foram verificados, reabertos pelo manifesto e exportados. Os percentis 10 e 90 coincidiram com o Float32 de controle em −14,50 e +5,20 V. `TestCaptureRotation` cobre a abertura do manifesto V4 e `TestAcqdArguments` continua cobrindo os cabeçalhos anteriores. Artefatos em `/tmp/librescope-v4-live-jq4_b4a0`. Unidades de transdutores na apresentação/exportação e calibração rastreável ainda requerem validação.

### C18/C19 — Taxas de Roll físico via USB/IP

No WSL2 x86-64, daemon Release com a temporização de `791a8c2`, Hantek ARM 1.9 e acesso por `plugdev`. Uma gravação de cinco segundos por configuração. A taxa gravada divide as amostras verificadas na captura pela duração solicitada. O tempo de parede do processo, que inclui inicialização e verificação, ficou entre 5,23 e 5,24 s por execução.

| Canais ativos | Índice | Taxa nominal (Sa/s por canal) | Taxa gravada (Sa/s por canal) | Blocos |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 10 | 401,0 | 397,8 | 751 |
| 8 | 10 | 89,1 | 88,2 | 195 |
| 1 | 8 | 2.006,0 | 1.983,2 | 717 |
| 8 | 8 | 445,8 | 441,0 | 768 |

As quatro capturas tiveram CRC válido, trailer normal e zero lacunas registradas. As taxas gravadas ficaram até 1,2% abaixo das nominais. Isso mede a entrega de amostras ao gravador em Roll, sem calibrar o oscilador do ADC ou medir o limite do modo Triggered. Artefatos em `/tmp/librescope-roll-rate-ydgdhsq3` e probe em `.work/measure-wsl2-physical-roll.py`.

### C18/C19 — Janela e cadência do Triggered físico

No mesmo WSL2, Hantek ARM 1.9, trigger Auto e CH1 na saída de calibração. Uma gravação de cinco segundos por configuração, com CRC e trailer normal e zero lacunas registradas nas quatro capturas.

| Canais ativos | Índice | Taxa nominal dentro da janela | Amostras por canal e janela | Janelas em 5 s |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 2,4 MSa/s | 4.000 | 17 |
| 8 | 0 | 300 kSa/s | 500 | 17 |
| 1 | 3 | 200 kSa/s | 4.000 | 15 |
| 8 | 3 | 25 kSa/s | 500 | 15 |

No índice 3, 285 intervalos entre bordas ascendentes de CH1, calculados dentro das janelas, mediram 200 amostras com um canal e 25 com oito canais. As duas configurações correspondem a 1 kHz com a taxa nominal. No índice 0, nenhuma janela forneceu duas bordas ascendentes pelo limiar usado. A captura confirma a entrega de janelas naquele índice, e a aferição do clock de 2,4 MSa/s exige uma referência com mais ciclos por janela. Artefatos em `/tmp/librescope-triggered-rate-9ywohwy7`.

A análise das bordas opostas, com limiar no ponto médio entre mínimo e máximo do CH1 e sem cruzar janelas, encontrou no índice 0 exatamente 1.200 amostras em cada um dos 17 intervalos altos e dos 17 baixos com um canal. Com oito canais, os mesmos 34 intervalos tiveram 150 amostras cada. As contagens são compatíveis com meio período de 500 µs do sinal interno e com as taxas nominais de 2,4 MSa/s e 300 kSa/s, respectivamente. A referência interna permite essa comparação de escalas, sem aferição independente do clock nem conclusão sobre a ocorrência intermitente de pulsos curtos registrada em outros ensaios. Probe local em `.work/measure-triggered-width.py`.

### C20 — Pacote headless ARM64 emulado

- Código em `4095052` com a correção de arquitetura CPack, GCC 13.3 cruzado em WSL2 Ubuntu 24.04, libusb ARM64 1.0.27, Release e GUI desativada. O CPack anterior etiquetava o `.deb` como `amd64` apesar do ELF AArch64. Após a correção, `dpkg-deb -f` informa `arm64`, os nomes do `.deb` e do TGZ têm sufixo `Linux-arm64` e o `librescope_acqd` extraído é idêntico nos dois pacotes.
- QEMU user mode executou os binários do `.deb` como usuário sem privilégios. O doctor inicializou libusb, com aviso de aparelho ausente no ensaio. O daemon gravou 4.000 amostras simuladas com CRC e trailer e o exportador gerou CSV de dez amostras. Seis testes ARM64 passaram, incluindo `TestDSP`, `TestSampleContract`, `TestBlockPool`, `TestLsrecIntegrity`, `TestIndexedCaptureReplay` e `TestStreamingExport`.
- Pacotes e smoke em `/tmp/librescope-arm64-verify.PRTvvf`, configuração local em `.work/aarch64-wsl2.cmake`. Os binários deste ensaio usam símbolos de glibc 2.38 e libstdc++ `GLIBCXX_3.4.32`. Para outra distribuição, use o sysroot dela ou compile nativamente. A execução em Raspberry Pi físico, o USB e a interface gráfica ARM continuam por validar.
- Revalidação do build em `481621e`: passaram 25 casos CTest executados diretamente via emulador e seis testes de integração Python com wrappers QEMU para os executáveis ARM64. O `TestBenchmarkPipeline` atingiu o timeout padrão de 30 s no CTest e completou em execução direta com limite de 180 s. `TestDoctorPassive` completo e o smoke de instalação original usam subprocessos ELF diretos, fora dos wrappers. O ensaio de instalação acima executou separadamente os binários extraídos. Logs no build `/tmp/librescope-arm64-build.sSgjG0` e em `/tmp/librescope-arm64-python.i1c9KO`. Pacotes copiados para `.work/arm64-verified/`, acompanhados de `SHA256SUMS` conferido.
- Nova execução com um registro temporário AArch64 no `binfmt_misc` do WSL2 encaminhou também os subprocessos ELF ao QEMU. Passaram **33/33** testes CTest headless como usuário sem privilégios, incluindo `TestDoctorPassive` e `TestLinuxInstalledHeadless` completos. O benchmark ficou fora desse comando e tem a execução direta registrada acima. O registro temporário foi removido depois do teste. Log em `/tmp/librescope-arm64-interpreter-kq92k8ua/ctest.log`.
- Revalidação de `b13c560`, ARM64 GCC 13.3 Release headless, via QEMU user mode no WSL2. Passaram **9/9** testes direcionados de formatos legados, integridade, gravação, rotação, fila, pool, preview, replay e exportação em 9,93 s. O pacote `.deb` ARM64 foi extraído sem privilégios em caminho Unicode fora do checkout. O doctor passivo rodou, a captura simulada de oito canais encerrou com nove blocos verificados e zero lacunas, e o CSV exportou 16 amostras por canal. Pacote e SHA-256 em `.work/arm64-verified/b13c560`. Logs de CTest em `/tmp/librescope-arm64-build.sSgjG0/head-b13c560-ctest.log` e do pacote em `/tmp/librescope-arm64-smoke.pGvX9p`. O ensaio não substitui a execução no Raspberry Pi.

### C10/C19 — IPC de análise profunda com oito canais

- Base `791a8c2`, daemon Qt 6.4.2 Release no WSL2, socket Unix, cliente Python sem privilégios. Simulador Roll no índice 3, oito canais Float32, histórico de 8 MiB, gravação habilitada. Após 1,5 s de aquecimento, o cliente solicitou `latest` com `analysis_blocks=128`, `analysis_points=65536`, posições do preview e medidas, incluída a revisão da última resposta. Conferiu todas as contagens após decodificar base64. A janela se manteve entre 62.000 e 65.536 pontos por canal e o preview manteve 512 por canal.

| Cadência de consulta | Respostas profundas | Maior resposta | Mediana / máximo da chamada | Blocos gravados | Pico da fila |
| --- | ---: | ---: | ---: | ---: | ---: |
| Sem consultas de análise | 0 | — | — | 651 em 6,50 s | 1 |
| Intervalo de 500 ms | 10 | 2.847.096 bytes | 42,65 / 55,49 ms | 605 em 6,04 s | 1 |
| Intervalo de 200 ms | 26 | 2.847.070 bytes | 40,45 / 44,68 ms | 655 em 6,54 s | 1 |

- As três capturas mantiveram cerca de 100 blocos/s, com zero rejeições, lacunas ou overruns e trailer LSREC normal. A latência inclui transporte e parsing JSON no cliente, com uma execução por perfil. Não cobre renderização Qt, percentis de uma campanha longa nem vazão física do Hantek. Dados em `/tmp/librescope-deep-ipc-4bo7m_y5/summary.json` e probe em `.work/probe-wsl2-deep-ipc.py`.
- A GUI passou a solicitar apenas as amostras quando calcula medidas localmente sobre a janela de análise. O daemon deixa de calcular e serializar medidas de um bloco que o cliente descartava. Repetindo o probe de oito canais sem `include_measurements`, as maiores respostas ficaram cerca de 1 KiB menores e as três capturas continuaram sem perdas registradas. A mediana a 200 ms foi 42,70 ms, frente a 40,45 ms na execução anterior. Uma rodada por perfil não demonstra ganho de latência. `TestLocalService` em Windows confirmou o contrato do pedido e o fluxo de análise. Dados em `/tmp/librescope-deep-ipc-u5mo99m_/summary.json`.

### C11/C19 — Integração do RMS de ciclo

O cálculo mantém a integral do quadrado do sinal linear por partes. Agora interpola apenas as extremidades fracionárias do intervalo e usa diretamente as amostras nos segmentos interiores. `TestTwentyMeasurements` confere um caso analítico com cruzamentos fracionários e uma lacuna seguida de um ponto fora da janela temporal. Os dois testes de medidas passaram no Windows Release. Uma rodada A/B do benchmark sintético de 20 medidas e oito canais, MinGW 13.1 x64, reduziu a mediana de 16,16 para 11,10 ms e o P95 de 17,24 para 11,82 ms em 250.000 amostras por canal. Os quatro tamanhos medidos tiveram redução da mediana. JSONs locais em `.work/cycle-rms-before.json` e `.work/cycle-rms-after.json`.

No A/B ARM64 via QEMU user mode, GCC 13.3 Release, a mediana para 250.000 amostras por canal foi de 473,94 ms antes e 278,93 ms depois de `849fc53`. O P95 foi de 514,22 para 312,60 ms. Os quatro tamanhos medidos tiveram redução da mediana e `TestDSP` passou. Havia compilação x86-64 concorrente durante as duas execuções, portanto o resultado é direcional. JSONs no WSL2 em `/tmp/librescope-arm64-python.i1c9KO/rms-before.json` e `rms-after.json`.

O build WSL2 x86-64 Qt 6.4.2 Release de `849fc53` passou 53/53 em 20,90 s com `XDG_RUNTIME_DIR` privado e Xvfb. Logs em `/tmp/librescope-qt-wsl2.fS9rKc/current-build.log` e `current-ctest.log`.

### C06/C19 — Publicação sob contenção

- Base `3e9b0aa`, WSL2 x86-64, GCC 13.3 `-O3`, histórico de 16 MiB. Três processos independentes executaram cada perfil, após aquecimento de 1.200 lotes. Cada perfil mediu 20.000 publicações de lotes de oito canais × 500 floats, sem pausas de aquisição. No perfil concorrente, dois leitores fizeram cópias contínuas de janelas de 32 blocos de CH1.

| Leitores | P50 por rodada | P95 por rodada | P99 por rodada |
| ---: | ---: | ---: | ---: |
| 0 | 6,7–7,4 µs | 8,3–10,5 µs | 47,8–49,3 µs |
| 2 | 7,9 µs | 59,9–60,5 µs | 109,7–122,4 µs |

- Nenhuma publicação foi recusada. Os dois leitores completaram de 310.343 a 376.282 consultas por processo, sem consultas inválidas. A retenção final foi de 16.773.440 bytes em todos os perfis. O pico de RSS de cada processo, incluindo ambos os perfis, ficou entre 20.668 e 20.792 KiB. O aumento de P95/P99 caracteriza a contenção nesse ensaio sintético. O cenário combinado com gravação e DSP e o perfil Raspberry Pi ainda exigem medições próprias. Fonte local em `.work/history-contention-probe.cpp`.
- A/B alternado em três pares de processos, `3e9b0aa` e `3bfe013`, com o mesmo probe. Com dois leitores, o P95 passou de 59,8–60,4 µs para 59,8–61,8 µs e o P99 de 116,3–123,5 µs para 110,9–146,6 µs. Todas as rodadas tiveram zero recusas e a mesma retenção final. A amostra não demonstra ganho de latência. A mudança remove o crescimento do contêiner de reservas sob o mutex.

### C03 — Unidade física no replay e na exportação

- Em `0d993fa`, passaram 4/4 testes direcionados no WSL2 headless Debug com ASan/UBSan, incluindo replay USB, gravação, envelope de preview e replay indexado. A suíte direcionada no build Qt Release passou 8/8, incluindo argumentos e IPC do daemon.

- Os testes de exportação e replay indexado passaram no WSL2 em `bc8aa5d`. O fixture raw V4 exporta `CH3_A`, preserva os valores convertidos e rejeita uma seleção que atravessa a mudança de unidade do mesmo canal. Um recorte com unidade constante segue exportável.
- Os dois testes Qt Quick passaram em sequência no WSL2. O replay raw V4 exibe o máximo de 1,00 A após mudar a ponta ativa para tensão. Ao abrir uma captura Float32 legada, a unidade volta a volts. Uma execução anterior em paralelo falhou no botão de zoom por toque, antes do novo cenário de replay. Essa rodada usou arquivos sintéticos.
- As janelas indexadas mantêm a unidade física inclusive após decimação. `TestIndexedCaptureReplay` verifica a recusa de uma janela que mistura unidades para um canal e a exportação de outro canal com unidade constante nos mesmos segmentos.
- As medições do daemon incluem a unidade física por canal. No WSL2, `TestLocalService` verificou que configurar uma ponta local em amperes mantém em volts a leitura recebida do simulador remoto. Os dois testes Qt Quick também passaram na mesma rodada.
- O backend USB passou a anexar a transformação nominal de cada canal ao lote, inclusive no modo raw16. O preview usa essa transformação para converter amostras. Com o serviço ativo, o histórico recebe as amostras físicas e a unidade da ponta junto com os códigos ADC, após a submissão à fila de gravação. `TestUsbReplay` confere a coerência entre os códigos, a transformação e os valores físicos. `TestPreviewEnvelope` verifica ganho, zero, offset, ponta, inversão e unidade em um lote raw16 sintético. A validação ao vivo do serviço com o Hantek continua pendente enquanto a gravação prolongada ocupa o aparelho.

### C04 — Qualidade temporal no replay LSREC

- `TestIndexedCaptureReplay` verificou uma janela iniciada dentro de um bloco e atravessando duas lacunas. O CSV conserva as duas marcas e os timestamps estimados inclusive quando a segunda marca coincide com o início de um lote de exportação. Os dois smokes Qt Quick no WSL2 verificaram que, ao alternar por toque entre os blocos vizinhos de uma lacuna, o cursor acompanha o valor do bloco exibido e sinaliza 256 ms como fora do bloco de 256 amostras a 1 kSa/s. FFT e MATH também usam o bloco exibido nesse cenário.

- Os leitores sequencial e indexado usam a taxa do cabeçalho para análise intrabloco e a classificam como inferida. O cabeçalho disponível não identifica o relógio que determinou a taxa. O teste indexado confirma essa classificação em ambos os leitores e numa janela de um único bloco. Janelas com mais de um bloco ou envelope decimado não declaram um eixo uniforme no lote agregado. Ao atravessar uma lacuna, a janela propaga a marca de descontinuidade.

### C05 — Lacunas registradas e estado de integridade

- O gravador conserva as marcas explícitas de lacuna ao recuperar um LSREC. O auditor usa `RecordedGaps` quando verifica os blocos e encontra lacunas ou erros de aquisição registrados. Um salto de sequência sem marca continua sendo classificado como corrupção. A presença do trailer é informada separadamente, e o código de saída da auditoria continua sinalizando capturas com lacunas.
- A campanha raw16 V4 adiciona 460 truncamentos e 460 inversões de um bit a uma captura de quatro canais. A auditoria e o índice rejeitaram cortes parciais e alterações de cabeçalho, extensão, blocos e trailer. O índice manteve acessíveis os prefixos cortados exatamente na fronteira de um bloco. A recuperação recusou publicar um arquivo para cada cabeçalho inválido. `TestLsrecIntegrity` passou no Windows Release em 8,87 s e no WSL2 com ASan/UBSan em 1,57 s.

### C10/C19 — Cópia de amostras na redução para preview

- A redução min/max passou a alocar os vetores físicos na capacidade da saída. Antes, copiava o lote físico inteiro e reutilizava o começo desses vetores para o envelope. O A/B comparou `e529e40` com a alteração, WSL2 x86-64 e GCC 13.3 `-O3`. Foram três pares de processos em ordem alternada, 50 chamadas de aquecimento e 400 medições por tamanho, com oito canais sintéticos e saída de 512 pontos por canal. As duas gravações prolongadas continuavam em segundo plano.
- Com 65.536 amostras por canal, os P50 por rodada passaram de 2,29–2,66 ms para 1,43–1,66 ms. Os P95 passaram de 2,84–3,46 ms para 1,80–2,24 ms. Em 4.000 amostras, os P50 ficaram entre 69 e 75 µs nas duas versões, com sobreposição entre os resultados. As assinaturas dos envelopes foram iguais. A medição cobre a redução em CPU, sem incluir IPC ou renderização. `TestPreviewEnvelope` e `TestLocalService` passaram. Fonte e resultados locais em `/tmp/librescope-preview-ab.ciiCOx`.
- O daemon passou a usar uma referência imutável ao snapshot para serialização e decimação fora do mutex. O produtor reutiliza os vetores enquanto nenhum leitor segura a revisão anterior. O teste confirmou que a revisão retida permanece íntegra ao publicar dados novos e ao limpar o preview durante recuperação USB. A regressão do IPC compara os índices do envelope com as amostras de análise. No microbenchmark WSL2 `-O3`, com o mesmo snapshot sintético de oito canais × 65.536 pontos e três pares de processos, obter uma cópia levou P50 de 52,1–53,9 µs. Obter a referência levou 6,5–7,4 µs. Essa medição isola a obtenção do snapshot. A alteração ainda precisa de uma medição completa de IPC e renderização. Fonte e saídas em `/tmp/librescope-preview-share.dJovz3`.
- A/B do IPC em `cb674e7` e `0b379bc`, builds headless limpos GCC 13.3 Release, WSL2, socket Unix, simulador Roll de oito canais, histórico de 8 MiB e gravação simultânea. Três pares em ordem alternada, com 25 pedidos a cada 200 ms por execução após 1,5 s de aquecimento. A resposta incluiu janela de 62.000–65.536 amostras por canal e 512 pontos de preview com posições por canal, sem tabela de medidas. O cliente verificou os 4.096 pontos de cada preview contra os índices na janela de análise.

| IPC deep, por execução | P50 | P95 | Maior resposta |
| --- | ---: | ---: | ---: |
| Cópia do snapshot | 46,23–48,63 ms | 52,86–64,75 ms | 2.846.033 bytes |
| Referência ao snapshot | 45,62–49,22 ms | 51,15–55,09 ms | 2.846.014 bytes |

- As seis execuções gravaram 636 blocos cada, pico da fila de um bloco, zero perdas e trailer normal verificado. As medianas se sobrepõem. A remoção da cópia por si só não demonstrou ganho consistente de latência de ponta a ponta nesse perfil, que inclui produção e transporte do JSON, leitura e parsing no cliente. A verificação das posições rodou fora da janela medida e o ensaio não incluiu renderização. Sondas e resultados em `/tmp/librescope-ipc-ab.hxe0qO`.
- Na mesma configuração de IPC, a codificação Base64 passou a processar três bytes por grupo e preencher uma string do tamanho final. Doze comparações byte a byte com o encoder Python cobriram buffers vazios, as duas formas de padding e até 65.536 amostras com padrões de bits aleatórios. O A/B contra `0b379bc` em três pares alternados reduziu os P50 de 42,56–44,46 ms para 38,84–39,41 ms e os P95 de 51,32–54,10 ms para 43,06–45,56 ms. Foram 25 respostas por execução, todas com os 4.096 pontos de preview verificados. As gravações tiveram 635–637 blocos, pico de fila de um bloco, zero perdas e trailer normal. O protocolo JSON, o formato Float32 little-endian e o volume das respostas foram preservados. A medição inclui socket e parsing no cliente, sem renderização. `TestLocalService` e `TestAcqdArguments` passaram. Sondas e resultados em `/tmp/librescope-ipc-base64.rkahMT`.
