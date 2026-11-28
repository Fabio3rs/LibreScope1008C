# Arquitetura: inventário e plano da refatoração do RPC

Revisão de partida: `4ea0ed18`, com as correções `cf373313`, `2fac0422` e `62eb47f3`.
Este documento é curto de propósito. Os resultados ficam nos commits, nos testes e em
[`ipc-benchmarks.md`](ipc-benchmarks.md).

## Inventário

### Responsabilidades concentradas

| Arquivo | Linhas | Responsabilidades misturadas |
|---|---:|---|
| `src/presentation/oscilloscope_controller.cpp` | 4.605 | Cliente IPC (QLocalSocket, fila `pending_`/`deferred_`, parse JSON de cerca de 350 linhas), simulador, replay LSREC/AMR/DRC/CSV, exportação, calibração, FFT, MATH, X–Y, cursores, referências, gerador, sessões, relatórios, histórico local |
| `src/service/local_server.cpp` | 1.089 | `Session`: validação de configuração, ciclo de vida do worker, gerador, consultas de histórico, montagem de preview e análise, serialização JSON e Base64, dispatch por string `op` |
| `tools/librescope_acqd.cpp` | 1.405 | CLI, ferramentas de inspeção e recuperação, e `run_acquisition` (dispositivo, gravação, rearme USB, publicação). O servidor chama `run_acquisition` montando um `argv` de strings |
| `qml/MainWindow.qml` | 1.483 | Layout principal, faixa de diagnóstico, controles de canal, trigger, aquisição, replay e telemetria |

### Dependências

```
QML ──► OscilloscopeController ──► (QLocalSocket, JSON) ──► local_server Session ──► run_acquisition(argv)
             │                                                     │                      │
             ├─► SimulatedDevice / replay / DSP (em processo)      └─► Preview, AcquisitionHistory
             └─► AcquisitionHistory local                                 ▲
                                                       RecordingQueue ◄───┘ (gravação independe do preview)
```

A gravação já é independente da GUI: `run_acquisition` encaminha cada lote à
`RecordingQueue` antes de publicar o preview, e o `Preview` descarta frames
em vez de bloquear.

### Usos de JSON

| Local | Finalidade | Decisão |
|---|---|---|
| `local_server.cpp` ↔ `oscilloscope_controller.cpp`, `test_local_service.cpp`, `test_generator_backend.cpp`, `test_service_shutdown.py` | RPC interno, amostras de preview (arrays JSON de números), janelas de análise (float32 em **Base64**), raw16 (arrays JSON) | **Remover**: substituir por RPC binário tipado |
| `ipc_limits.hpp` | Limite dimensionado para JSON+Base64 | Redimensionar para o payload binário |
| `rotating_capture_writer.cpp`, `indexed_capture_reader.cpp`, `librescope_recovery.cpp`, `librescope_export.cpp` | Manifesto `*.manifest.json` de sessões gravadas, lido por humanos e pelos scripts de auditoria (`tools/audit_soak_manifest.py`) | **Manter**: arquivo persistente legível, usado por ferramentas externas e com gravações existentes |
| `session_document.cpp`, `probe_profile.hpp`, `hantek_cli --import-set-vertical` | Documento de sessão e perfis de sonda salvos pelo usuário (editáveis) | **Manter**: configuração para edição humana |
| `librescope_acqd --inspect/--info`, `result.json`, `librescope_doctor --json` | Saída de CLI para humanos e agentes | **Manter**: interface externa pedida explicitamente |
| `oscilloscope_controller.cpp` (`get/applyChannelCalibrationProfile`) | Ponte QML↔perfil (json11 → texto → QJsonObject) | Manter (API QML); conversão secundária fora do caminho crítico |
| `report_generator.cpp` (PNG em Base64 no HTML) | Relatório HTML autocontido | **Manter**: interoperabilidade externa |

### Caminhos críticos (medidos em [`ipc-benchmarks.md`](ipc-benchmarks.md))

- **Cópias e alocações no servidor:** a cada `latest`, o servidor cria um `json11::Json` por amostra (8×512 de preview e 8×512 de posições), dizima de novo em vetores temporários e codifica até 8×65.536 floats em Base64.
- **Janelas de várias amostras:** são concatenadas em `combined` (uma cópia).
- **Cliente:** `QJsonDocument` converte cada número e decodifica Base64 para um `QByteArray` temporário antes do `memcpy`.
- **Polling:** o timer do controller pede `latest` a cada 50 ms (ou 150 ms em repouso), mesmo sem revisão nova. Em modo contínuo, o polling vazio custa cerca de 30% de CPU do daemon para entregar os mesmos 9 frames/s.
- **Bloqueio:** o mutex global da `Session` fica preso durante toda a serialização do `latest`. Um `status` de outro cliente espera o frame inteiro.
- **Estado duplicado:**
  - `service_config_` (QJsonObject) espelha a configuração confirmada da `Session`.
  - Estados de aquisição existem como strings (`state`, `acquisition_state`) e como `Preview::State`.
- **Caminho legado interno:** `Session` monta um `argv` de strings para chamar `run_acquisition`.

## Plano

1. **Núcleo RPC** `include/hantek/rpc`: codec, framing e dispatch, sem Qt.
2. **Contratos tipados** `include/hantek/service/rpc_contracts.hpp`:
   - um `Method` por operação atual;
   - `ServiceStatus` tipado;
   - `PreviewFrame` com cabeçalho tipado e blocos contíguos float32/u32;
   - páginas de histórico com raw16 em bloco.
3. **Servidor**:
   - `Session` passa a receber structs, e a validação vira tipos (enums e máscaras no lugar de strings);
   - transporte com frames e full-duplex: um leitor e um escritor por cliente, com fila de saída limitada;
   - assinatura de preview por notificação de revisão do `Preview`, com política "último frame vence" e taxa máxima por assinante;
   - comandos não esperam frames grandes, porque o frame de preview é serializado fora do mutex da sessão a partir do snapshot imutável.
4. **Cliente**: `AcquisitionClient` (Qt) extraído do controller, com:
   - requisições correlacionadas;
   - timeouts;
   - eventos `status` e `preview` como sinais;
   - fim do polling de `latest`.

   O controller passa a consumir structs.
5. **Migrar** `test_local_service`, `test_generator_backend` e `test_service_shutdown.py` (codec mínimo em Python).
6. **Remover** o RPC JSON (sem adaptador legado: todos os clientes são internos) e redimensionar `ipc_limits.hpp`.
7. **Benchmark comparativo** com a mesma carga.
8. **Extrair responsabilidades** do controller seguindo as fronteiras reais (cliente IPC, replay/exportação, gerador) e dividir `MainWindow.qml`.

O protocolo USB e o formato LSREC não mudam.

## Resultado

Commits: `12501386` (núcleo RPC), `63af3b4e` (contratos), `81f6ba1f` (migração), `ddd73d72` (opções tipadas), `68ebd5d1` e `0cb2430e` (benchmarks), `82bd4b77` (QML), `b5e9b61b` (divisão do controller), `9c8ade4f` (`PatternEditor`), `d07d6ca3` (`SpectrumEngine`), `efa4e5bd` (`replay_frames`), `bf1c31f2` (API do gerador no `GeneratorController`), `e875af82` (respostas diretas no transporte), `243a00d1` (`ReplayState`), `306f5c3a` (benchmark com o Hantek), `e677a612` (`MathEngine`), `9d1e157d` (`XyEngine`), `df11443b` (`CursorEngine`), `56a33ebc` (`ReferenceStore`) `aa923ad5` (contratos fora do controller: `remote_view` e API de comandos do `ServiceLink`), `7fbaa024` e `dbd8e005` (engines expostos ao QML), `d9f3a575` (`GeneratorOutput`), `28b87cdb` (`ReferenceChannel`), `b7e50235` (`InterfacePreferences`), `d1d9f3b4` (`RecordingSettings`), `e29ddd29` (divisão do daemon), `054e5669` (divisão do `MainWindow.qml`), `12f31a3b`, `3c8cc86d` e `4f40bb02` (`ReplaySession`), `1bfc9690` (suíte headless em builds cruzados estáticos) e `f71b9dfa` (`AutomotiveDiagnostics`) `499fa88d` (suíte completa sob QEMU em ARM64) e `9b6294e6` (seções de sessão por componente), `01cf036c` (seções do `AnalysisToolsDialog`) e `37fc4e02` (unidades do `AcquisitionSession`).

### Arquitetura resultante

```
QML ──► OscilloscopeController ──► ServiceLink ──► AcquisitionClient ══ RPC binário ══► RpcPeer (leitor + escritor por cliente)
          │ (aplica status e frames)    (ordem, assinatura)  (correlação, timeouts)                │
          │                                                                                         ├─► AcquisitionSession ──► run_acquisition(AcquisitionOptions)
          └─► simulador, replay, análise, gerador, sessões (em processo)                            └─► PreviewEncoder ◄── Preview (snapshot imutável, notificação)
                                                              StatusBroadcaster ──► eventos status_changed / preview.frame
```

- **Núcleo RPC** (`include/hantek/rpc`, sem Qt):
  - `wire.hpp`: codecs little-endian explícitos, enums validados, vetores numéricos em bloco e views sem posse (`ArrayView`, `ChunkedView`, `ByteView`);
  - `frame.hpp`: cabeçalho de 20 bytes e montagem com leituras parciais;
  - `rpc.hpp`: `Method`/`Event` com IDs FNV-1a, colisões verificadas em compilação e no bind, e `Dispatcher`;
  - `schema.hpp`: descrição JSON para ferramentas externas.
- **Contratos** (`rpc_contracts.hpp`): 19 métodos e 2 eventos sobre structs. Strings e números decimais viraram enums, máscaras e inteiros de 64 bits. As amostras viajam como blocos float32 e uint16.
- **Servidor**:
  - `AcquisitionSession`: estado, validação tipada, worker, gerador e histórico, com mutex próprio;
  - `PreviewEncoder`: codifica a partir do snapshot e dos blocos retidos, sem cópia intermediária;
  - `rpc_server`: um par de threads por cliente, assinaturas e eventos só quando há mudança;
  - `local_transport`: `Outbox` limitado com contrapressão. No Windows, um evento OVERLAPPED por direção.
- **Daemon:** `run_acquisition(AcquisitionOptions)`. O `argv` ficou restrito à CLI.
- **Cliente:**
  - `AcquisitionClient` e `ServiceLink` concentram a comunicação;
  - o controller não faz mais polling nem parse;
  - `oscilloscope_controller.cpp` foi dividido por responsabilidade (serviço, replay, análise, gerador, sessão);
  - componentes com estado próprio saíram do controller:
    - `generator::PatternEditor`: o padrão do gerador, thread-safe e sem Qt;
    - `GeneratorController`: a API QML de edição do padrão;
    - `SpectrumEngine`: configuração, cálculo assíncrono e resultado do FFT;
    - `MathEngine`, `XyEngine` e `CursorEngine`: configuração, cálculo e resultado de MATH, X–Y e cursores, que recebem as janelas dos canais por callback (`ChannelWindow`);
    - `ReferenceStore`: a curva de referência e sua visibilidade, thread-safe;
    - `GeneratorOutput`: estado e operações da saída do gerador (start, stop, upload, readback) no simulador ou no serviço;
    - `ReferenceChannel`: a curva REF para o QML (estado, captura, arquivos RFC/AMR, medições);
    - `InterfacePreferences` e `RecordingSettings`: preferências de interface e opções de gravação;
    - `ReplaySession`: carrega, busca e avança capturas LSREC, sessões indexadas, DRC e CSV do Scope.exe, exporta para CSV e publica posição, indexação, visão geral e progresso. Chega à tela por uma interface `Display` (entrar em replay, nomear a fonte, canais ativos, mostrar/limpar/trocar o frame exibido, atualizar análises), que o controller implementa sobre o seu estado de exibição;
    - `session_sections`: cada componente salva e restaura a própria seção do documento de sessão;
    - `AutomotiveDiagnostics`: catálogos de presets e procedimentos e as análises de ignição, virabrequim, CKP/CMP e injetor, sobre os traços que o controller fornece;
  - o QML usa os engines diretamente (`scopeController.spectrum`, `.math`, `.xy`, `.cursors`), cada um com propriedades próprias. O mesmo vale para `.generator`, `.reference`, `.preferences`, `.recording`, `.replay` e `.automotive`. O controller deixou de repetir o estado deles e passou de 122 para 44 propriedades QML (12 delas são esses objetos), e de 4.805 para 2.762 linhas;
  - o controller não referencia mais nenhum tipo do contrato RPC:
    - `remote_view` traduz status e frames em `RemoteStatus` e `RemoteFrame`, e as configurações QML ↔ `AcquisitionConfig`;
    - o `ServiceLink` oferece comandos em termos de apresentação e decide o que depende do contrato (não reenviar uma configuração já confirmada, conferir a confirmação exata de um preset);
    - `read_replay_frame()`: leitura de frames de replay na thread de trabalho;
    - `ReplayState`: o estado da gravação aberta;
  - `MainWindow.qml` passou de 1.483 para 294 linhas. Primeiro saíram `ServiceConfigDialog`, `ChannelPanel` e `ReplayTimeDialog`; depois `MainToolBar`, `WaveformView`, `CaptureStatusBar`, `ReplayNavigator` e `MeasurementsPanel`. Esses componentes recebem o estado da janela como propriedades e avisam por sinais o que o usuário pediu; a janela mantém os atalhos e abre os diálogos.
- **Diálogo de análise:** `AnalysisToolsDialog.qml` passou de 637 para 134 linhas; cada aba é um componente (`FftSection`, `MathSection`, `XySection`, `ReferenceSection`).
- **Sessão de aquisição:** `acquisition_session.cpp` passou de 627 para 398 linhas; o histórico e o gerador ficaram em `acquisition_session_history.cpp` e `acquisition_session_generator.cpp`.
- **Daemon:** `tools/librescope_acqd.cpp` passou de 1.467 para 411 linhas (comandos offline e `main`):
  - `src/service/acquisition_options.cpp`: parser, ajuda e `plan_acquisition`, que valida a combinação de opções e deriva modo, taxas e fonte do trigger (`AcquisitionPlan`);
  - `src/service/acquisition_run.cpp`: `run_acquisition`, de 710 para 428 linhas, com `open_device`, `UsbRecovery` (rearme USB), `closure_reason` e os relatórios como funções;
  - a biblioteca `librescope_local_server` passou a conter o `run_acquisition` que ela chama. Antes ele só existia no executável, e o teste da máquina de estados compilava o fonte da ferramenta para obtê-lo.

### Ownership e buffers

- **Snapshot do preview:** o `Preview` publica `shared_ptr<const SampleBatch>` imutáveis e começa na revisão 1 (0 significa "nenhuma conhecida").
- **Codificação:** o frame é codificado fora do mutex da sessão. As views apontam para o snapshot e para os blocos do histórico, mantidos vivos durante a codificação.
- **Reuso de buffers:** os buffers de dizimação são reutilizados por conexão.
- **Recepção:** o cliente decodifica cada vetor com uma única cópia, do buffer de recepção para o `std::vector` de destino.

**Ainda há cópias:** no envio, a escrita no buffer de saída do socket; na recepção, a cópia acima. Isso não é zero-copy.

### JSON

| Uso | Situação |
|---|---|
| RPC entre daemon e clientes, amostras em Base64, `ipc_limits::max_reply_bytes` | **Removido** |
| `librescope_acqd --rpc-schema` | Novo: descrição para ferramentas externas, gerada das `WireFields` |
| Manifestos `*.manifest.json`, documentos de sessão, perfis de sonda | Mantido: arquivos persistentes editáveis ou lidos por scripts de auditoria; gravações existentes continuam legíveis |
| `--inspect-usb`, `--describe-rate`, `result.json`, `librescope_doctor --json` | Mantido: saída de CLI pedida explicitamente |
| `serviceSettings` e `configureServiceMask(..., settings)` no QML | Mantido como mapa de apresentação QML↔C++. Ele é derivado do status tipado e convertido de volta antes de sair do processo |
| Relatório HTML com PNG em Base64 | Mantido: arquivo autocontido para uso externo |

### Testes

| Ambiente | Resultado |
|---|---|
| Windows, MinGW 13.1, Qt 6.7 | 61/61 |
| Linux, GCC 13.3, Qt 6 | 61/61 |
| Linux, GCC 14.2 (a versão do CI) | 61/61 |
| Linux headless | 41/41 |
| ASan/UBSan, testes de RPC, serviço, gerador, FFT, sessão, argumentos e gravação do daemon | 17/17, sem relatórios |
| TSan (`TestServiceShutdown`: daemon e observador GUI instrumentados, vários clientes, cliente parado, desligamento; `TestPatternEditor`; `TestRpcWire`) | 0 avisos |
| ARM64 e ARM32 sob QEMU (codec e contratos, com vetores golden) | Passou |
| Build headless completo para ARM64 e ARM32 (GCC 13.3 cruzado, binários estáticos, libusb 1.0.27 sem udev), suíte sob QEMU | 39/39 em cada arquitetura |
| Build completo com a GUI Qt Quick para ARM64 e ARM32 (Qt 6.4.2 multiarch, ferramentas Qt do host), suíte sob QEMU, offscreen | 60/60 em cada arquitetura |
| libFuzzer, frames e decodificadores | 385 mil execuções, sem falhas |
| Codec do núcleo também com GCC 16.2 e Clang 23 no Windows | Passou |

Regressões encontradas e corrigidas:

- **Histórico local:** reiniciava a cada tick.
- **Cancelamento:** antes do primeiro bloco, ele terminava em `error`.
- **Revisão 0:** colidia com o sentinela "nenhuma conhecida".
- **Desligamento:** travava se o endpoint já existisse.
- **Testes do CI no Windows:** `TestQuickSmoke` e `TestUsbReplay`.
- **Corridas nos relatórios:** a geração de relatórios lia o padrão do gerador e a curva de referência sem os respectivos mutexes.
- **Latência no Linux:** a primeira versão do transporte passava cada resposta para outra thread, com cerca de 0,3 ms a mais por requisição. As respostas agora saem direto da thread leitora.

### Limitações

- **Hardware:**
  - nenhuma medição em ARM físico (só QEMU);
  - o Hantek físico foi medido via USB/IP no WSL2 (benchmarks e gravação de ponta a ponta); o caminho USB nativo do Windows não foi medido com o RPC novo.
- **TSan:** `TestLocalService` e `TestGeneratorBackend` não rodam sob o TSan do GCC 13, que aborta em `fork` via `QProcess`.
- **Controller:** continua expondo ao QML o estado que é seu (canais, trigger, aquisição, status do serviço e telemetria do histórico), em 43 propriedades. Os comandos de replay ficam no `ReplaySession`; o controller só implementa a interface de exibição que eles usam, e mantém o replay AMR, que o simulador reproduz.
- **Raspberry Pi:** fora do escopo desta rodada.
- **ARM:** o build headless (núcleo, gravação, USB, serviço RPC, daemon e testes) passa sob QEMU em ARM64 e ARM32; o build completo com a GUI Qt Quick, nas duas.
  - Com um emulador configurado (`CMAKE_CROSSCOMPILING_EMULATOR`), o limite de cada teste é multiplicado por 20: a geração do relatório PDF leva cerca de 230 s sob QEMU.
  - O build com a GUI revelou uma corrida em `TestReferenceTrace`: o teste injetava um lote e capturava a referência enquanto o simulador, iniciado pelo controller, substituía o lote exibido. O teste agora para o controller antes.
  - Com link estático, `TestRecoverySyncFailure` não é registrado: ele injeta a falha via `LD_PRELOAD`. Continua rodando nos builds dinâmicos.
- **Testes intermitentes:** com `ctest -j 4` no Windows, `TestServiceShutdown` falhou 2 vezes e `TestManualSoakWorkflow` 1 vez, em cerca de 37 execuções completas; nas últimas 22 (incluindo 4 com `-j 6` e saída de falha capturada) não falharam. Isolados e em subconjuntos repetidos, passam. A saída da falha não foi capturada, e a causa não foi identificada; o teste tem esperas de 4–8 s por inicialização, status e desligamento.
- **Conexão nova no Windows:** a primeira chamada de uma conexão binária leva 7–11 ms (1–2,5 ms no Linux). Depois disso, a latência fica abaixo de 1 ms.

### Trabalhos futuros opcionais

- Transporte por memória compartilhada para o plano de dados.
- Medição em Raspberry Pi.

### Validação com o Hantek físico

Com o aparelho anexado ao WSL2 (`usbipd attach`, busid 1-18):

- **`--inspect-usb`:** leu firmware ARM 1.9 e temperatura de calibração 1731.
- **RPC de ponta a ponta** (`tests/librescope_rpc.py`):
  - configurou USB com CH1 em 400 mV;
  - assinou o preview e recebeu 21 frames e 22 eventos de status;
  - gravou com rotação a cada 2 s, sem lacunas e sem perdas;
  - os 3 segmentos passaram no `--verify-file`;
  - refeito após a divisão do daemon: 20 frames, 3 segmentos verificados, e gravações diretas em roll e triggered (com borda, nível e pré-trigger) verificadas por CRC.
- **Benchmarks:** em `ipc-benchmarks.md`.
- **GUI Qt Quick (offscreen) contra um daemon gravando pela USB:**
  - exibiu o CH1 a 200 kSa/s, 34,8 ms após selecionar o serviço (45,3 ms até o frame verificado);
  - a gravação continuou depois que o cliente fechou e foi verificada (3 blocos, sem lacunas e sem perdas).
- **Observação:** o anexo USB/IP cai quando a VM do WSL2 desliga por ociosidade; é preciso refazer `usbipd attach --wsl --busid 1-18`.
