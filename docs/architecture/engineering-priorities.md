# Auditoria Arquitetural e Prioridades de Engenharia (P0 / P1 / P2)
## LibreScope1008C — Confiabilidade, Headless e CI Multiplataforma

### 1. Resumo Executivo das Implementações

Nesta etapa de consolidação do **LibreScope1008C** (C++23), o foco incidiu sobre estabilidade arquitetural, confiabilidade de concorrência e build, eliminação de gargalos no CI multiplataforma, expansão do protocolo USB consolidado via engenharia reversa em Ghidra e entrega do primeiro daemon de aquisição headless de alta taxa (`librescope_acqd`).

---

### 2. Prioridades Implementadas e Validadas

#### Prioridade P0: Build, Confiabilidade e CI Multiplataforma
1. **Desacoplamento de Arquivos Proprietários AMR:**
   - Em ambientes de Integração Contínua (CI) headless limpos onde os 87 arquivos proprietários `.amr` da Hantek não estão presentes, os testes (`test_amr_parser`, `test_automotive_presets`, `gtest_main`) utilizavam antes caminhos fixos no disco.
   - Implementado teste de round-trip sintético bit-a-bit (`test_synthetic_roundtrip_serialization`) e gerador sintético de sinais de ignição e atuadores.
   - Quando os arquivos locais proprietários estão presentes, a validação completa de regressão continua sendo executada normalmente. Em CI desprovido deles, os testes executam via mocks e fixtures sintéticas com `GTEST_SKIP()`.
2. **Correção do Workflow GitHub Actions (`.github/workflows/ci.yml`):**
   - Corrigido suporte a submódulos com `submodules: recursive`.
   - Adicionados pacotes Qt Quick completos para o ambiente Linux Ubuntu 24.04 / GCC 14 (`qt6-declarative-dev`, `qml6-module-qtquick*`, `libqt6quick*`).
   - Substituído o script de toolchain Windows defasado pela action oficial `jurplel/install-qt-action@v3` com ferramentas `tools_ninja tools_mingw1310`.
3. **Resolução de Concorrência e Runtimes:**
   - Implementação estrita de cópia e movimentação explícitas na classe `SessionTelemetry`, gerenciando os membros `std::atomic` via snapshots relaxados/atômicos e eliminando erros de cópia deletada do compilador GCC 13.
   - Manutenção da política de zero deadlocks com `std::scoped_lock` e semáforos RAII.

#### Prioridade P1: Protocolo USB Consolidado e Aquisição Headless
1. **Engenharia Reversa HTNTLVDll.dll (EV-020, EV-021, EV-022):**
   - **Modo Roll:** Query de contagem com opcode `0xC7` (retorna 2 bytes little-endian com amostras disponíveis) seguido por drenagem em blocos de 64 bytes via opcode `0xC8` (32 palavras de 16 bits).
   - **Modo Scan:** Query de contagem com opcode `0xC9` e drenagem de blocos de 64 bytes com opcode `0xCA`.
   - **Sensor Térmico Interno MCU:** Identificada a palavra analógica multiplexada no final do stream, convertida pela fórmula física:
     $$V_{\text{sense}} = \frac{\text{adc} \times 3.3}{4095.0}, \quad T(^\circ\text{C}) = \frac{1.42 - V_{\text{sense}}}{0.00435} + 15.0$$
   - **Resolução de Escalas FFT (3.01 dB):** Identificado que o binário original `HTFFTDll.dll:0x10001350` calcula a escala logarítmica com base na tensão de pico ($20 \log_{10}(V_{\text{peak}})$), resultando em 0 dB para senoide de 1 V de pico. Foi adicionado o modo normativo `FftScaleType::DecibelsRms` (dBV relativo a $1\,\text{V}_{\text{RMS}}$, exatamente $-3.0103\,\text{dBV}$ para 1 V pico), mantendo ambas as opções selecionáveis.
   - **Análise de Ignição Secundária:** Normalização de $V_{\text{div}}$ corrigida para reproduzir a conversão de ADC counts $V = \frac{\text{adc} \times V_{\text{div}} \times 8.0}{4095.0}$ extraída de `MeasDll.dll:0x10001D00`.
2. **Formato de Gravação Streaming Append-Only (.lsrec):**
   - Cabeçalho global de 64 bytes com assinatura `LSREC01\0` (`CaptureFileHeader`).
   - Cabeçalho de bloco contíguo de 36 bytes com magic marker `0xAA55BEEF` (`BlockHeader`).
   - Verificação de integridade via CRC32 calculador `constexpr` para cada bloco.
   - Detecção em tempo real de saltos de sequência (`Flag_GapDetected`) e sobrecargas de buffer (`Flag_BufferOverrun`).
   - Resiliência a travamentos/quedas de energia com recuperação e leitura até o último bloco íntegro.
3. **Daemon de Aquisição Headless (`librescope_acqd`):**
   - Ferramenta nativa de linha de comando (`tools/librescope_acqd.cpp`) para operação sem monitor, ideal para servidores embarcados e Raspberry Pi.
   - Suporta modos `sim` e `usb`, seleção de canais ativos (1 a 8), configuração de taxa e duração em segundos.
   - Telemetria de console em tempo real exibindo taxa de blocos, kSa/s e MB/s.
   - Opção de autofiscalização `--verify` que relê e valida 100% dos blocos após a captura.

#### Prioridade P2: Otimização de Scene Graph e Benchmarking
1. **Alocação Zero no Scene Graph:**
   - Criação da rotina `ensure_geometry` em `qml/waveform_scenegraph_item.cpp`, reutilizando os buffers de vértices existentes (`geom->allocate()`) nos nós `QSGGeometryNode` em vez de invocar `new QSGGeometry` a 60 quadros por segundo.
   - Eliminação de churn de heap e redução expressiva da pressão sobre o alocador de memória em sessões contínuas.
2. **Esclarecimento dos Benchmarks de Renderização:**
   - Documentada a distinção entre a geração de geometria vetorial na CPU (decimação Min/Max) e a rasterização acelerada na GPU (OpenGL ES / Vulkan), comprovando o ganho de throughput que mantém a CPU livre para a aquisição de dados.

---

### 3. Matriz de Cobertura de Testes Automatizados (11/11 CTest)

| # | Teste CTest | Propósito | Status |
|---|---|---|---|
| 1 | `TestAmrParser` | Parsing e serialização bidirecional sintética | APROVADO |
| 2 | `TestSimulatedDevice` | Concorrência, geração sintética e threads de aquisição | APROVADO |
| 3 | `TestProtocol` | Encoders/decoders de comandos USB, Triggered, Roll e Scan | APROVADO |
| 4 | `TestAutomotivePresets` | Diagnósticos automotivos e análise de ignição secundária | APROVADO |
| 5 | `TestDSP` | FFT Cooley-Tukey, escalas Peak vs RMS dBV, DC/Nyquist | APROVADO |
| 6 | `TestUsbDevice` | Handshake de hardware com MockTransport | APROVADO |
| 7 | `TestCaptureRecording` | Formato `.lsrec`, escritor, leitor, telemetria e CRC32 | APROVADO |
| 8 | `TestGuiSmoke` | Interface Qt Widgets clássica com screenshot offscreen | APROVADO |
| 9 | `TestQuickSmoke` | Interface Qt Quick QML Scene Graph com 4 screenshots | APROVADO |
| 10 | `TestBenchmarkRenderer` | Benchmark de geração de geometria vetorial | APROVADO |
| 11 | `GoogleTestSuite` | Suíte integrada GoogleTest em C++23 | APROVADO |
