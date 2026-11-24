# Progresso da Missão de Paridade Funcional e Desempenho (G01–G40)
## LibreScope1008C — C++23 & Qt Quick

**Base de Planejamento:** Commit `0f7873b18dc0b770506a3668f5ee0d643fa5a7b2`  
**Data de Início:** 23 de novembro de 2026  
**Ambiente de Desenvolvimento:**
- **Sistema Operacional:** Windows x64 (10.0.26100)
- **Compiladores:**
  - MinGW-W64 GCC 13.1.0 (`C:/Qt6/Tools/mingw1310_64/bin/g++.exe`)
  - MinGW-W64 GCC 16.2.0 C++23 (`C:\mingw64_msvcrt_posix\bin\g++.exe`)
- **Framework GUI:** Qt 6.7.0 MinGW 64-bit (`C:\Qt6\6.7.0\mingw_64`) / Qt 6.11.0
- **Build System:** CMake 3.22.0-rc1, Ninja 1.13.2
- **USB:** libusb 1.0.30 (WinUSB / Windows HID / USBPcap)
- **Engenharia Reversa:** Ghidra Headless Analyzer, REA MCP, captures PCAPNG (`captura1.pcapng`, `captura2.pcapng`, `captura_tela_gerador.pcapng`, `nova_Captura.pcapng`, `nova_saida.pcapng`), binários originais em `Hantek1008C/` (`Scope.exe`, `HTHardDll.dll`, `HTNTLVDll.dll`, `MeasDll.dll`, `HTFFTDll.dll`).

---

## Tabela Mestra de Tarefas (G01 a G40)

| ID | Marco | Título | Prioridade | Estado | Dependências | Commit / Evidência | Próximo Passo |
|---|---|---|---|---|---|---|---|
| **G01** | M0 | Reconciliar o checkout e a validação | P0 | **Concluída** | Nenhuma | 18/18 testes CTest passando; baseline validado em `0f7873b` | Concluída |
| **G02** | M0 | Inventariar aplicativo original e escopo de paridade | P0 | **Concluída** | G01 | `docs/parity/feature-matrix.md` gerado; manifesto SHA-256 em `binary-inventory.md` | Concluída |
| **G03** | M0 | Revalidar referências e procedência | P1 | **Concluída** | G01 | `compatibility-matrix.md` revalidado com SHAs fixos e comparativo detalhado | Concluída |
| **G04** | M1 | Fluxo reproduzível no Ghidra | P1 | **Concluída** | G02 | Scripts em `tools/reverse_engineering/ghidra/`, exportação verificada | Concluída |
| **G05** | M1 | Corpus de comportamento e comparação diferencial | P0/P1 | **Concluída** | G02, G04 | Suíte `TestBehaviorCorpus`, geradores e `behavior-corpus.md` | Avançar para G06 |
| **G06** | M1 | Especificar formatos legados e configurações | P1 | **Concluída** | G02, G05 | AMR, RFC, DFR, SQU, SET | Especificação binária e parsers |
| **G07** | M1 | Dúvidas de protocolo e calibração | P0 | **Concluída** | G02, G04, G05 | EEPROM (B5/B6, F7/F8/FA), comandos E4..E9, fórmulas em `calibration.hpp` | Avançar para G08 |
| **G08** | M1 | Protocolo, memória e clock do gerador | P1 | **Concluída** | G02, G04, G05 | B7, B8, B9, BB, BC, BF, BA, EA; `digital_pattern.hpp`; `generator.md` | Avançar para G09 |
| **G09** | M2 | Unificar amostras, unidades, tempo e validade | P0 | **Concluída** | G01, G02 | `SampleBatch`, `ChannelTransform`, `TimeQuality`, `PhysicalUnit`, `unified-sample-contract.md` | Avançar para G10 |
| **G10** | M2 | Corrigir cálculos que comprometem análises | P0 | **Concluída** | G09, G05 | PreMeas corrigido, ignição desacoplada de V/div, `measurements-precision.md` | Avançar para G11 |
| **G11** | M2 | Janela inteira e eventos curtos no preview | P0 | **Concluída** | G09 | Decimação min/max cronológica em `include/hantek/dsp/decimation.hpp`, `Preview` e SceneGraph; `TestPreviewEnvelope` | Concluída |
| **G12** | M2 | Estados de aquisição, Single e gravação | P0 | **Concluída** | G09, G07 | Máquina de estados `Preview::State`, modo Single com parada limpa, `--no-record`, `TestAcquisitionStateMachine` (25/25 CTest) | Avançar para G13 |
| **G13** | M2 | Calibração, pontas e transdutores | P0/P1 | Pendente | G09, G07 | Perfis de ponta (1X, 10X, 20:1, CC-65) | Aplicação rastreável |
| **G14** | M3 | Evoluir LSREC com integridade | P0 | Pendente | G09 | Formato LSREC v2, CRC32, trailer | Garantia de integridade |
| **G15** | M3 | Controle de filas, perdas e custo | P0 | Pendente | G12, G14 | Buffer bounded, detecção de gaps | Orçamento de memória estrito |
| **G16** | M3 | Rotação, manifesto e orçamento de disco | P1 | Pendente | G14, G15 | Sessões multi-segmento | Gravação contínua 8h+ |
| **G17** | M3 | Durabilidade, recuperação e falhas de I/O | P0/P1 | Pendente | G14, G15, G16 | Injeção de falhas e recovery tool | Testes de interrupção abrupta |
| **G18** | M3 | Replay por janela, índice e cache | P1 | Pendente | G14, G15, G16 | Indexador temporal/bloco | Navegação em datasets > RAM |
| **G19** | M3 | Exportação por streaming (CSV, AMR, texto) | P1 | Pendente | G18, G09, G06 | Exportador assíncrono com progresso | Exportação parcial e integral |
| **G20** | M4 | 20 medidas automáticas do osciloscópio | P1 | Pendente | G05, G09, G10 | Vpp, Vmax, Vmin, Vmean, Vrms, Freq, etc. | Catálogo completo com tolerância |
| **G21** | M4 | Integração de FFT na aplicação | P1 | Pendente | G09, G10 | FFT assíncrona, janelas, escalas | Fluxo completo na UI |
| **G22** | M4 | Canais matemáticos (+, -, *, /, inv) | P1 | Pendente | G09, G10, G20 | Alinhamento temporal e propagação de unidades | Canal matemático ativo na UI |
| **G23** | M4 | Modo X-Y com preservação de fase | P1 | Pendente | G09, G11, G07 | Plot de Lissajous e defasagem | Modo X-Y na UI |
| **G24** | M4 | Cursores (Cruzado, Rastreio, H, V) | P1 | Pendente | G09, G11 | Cursores no domínio dos dados e toque | Acompanhamento de amostras |
| **G25** | M4 | Referências independentes e RFC | P1 | Pendente | G09, G11, G06 | Captura REF e importação RFC/AMR | Multi-referências |
| **G26** | M5 | Presets automotivos aplicam configuração real | P1 | Pendente | G12, G13, G25 | Presets configuram hardware/simulador | Validação dos 15 presets |
| **G27** | M5 | Catálogo automotivo e ajuda por procedimento | P1 | Pendente | G02, G26 | Guias, diagramas e procedimentos | Navegador de diagnósticos |
| **G28** | M5 | Análise de ignição e sinais reais no replay | P1 | Pendente | G10, G13, G20, G26 | Detecção de queima, dwell, CKP/CMP | Diagnóstico automatizado |
| **G29** | M6 | Modelo de padrão e editor digital | P1 | Pendente | G08, G06 | Editor de 8 trilhas D0..D7, SQU | Suporte 720° e dentes |
| **G30** | M6 | Gerador no backend USB e serviço | P1 | Pendente | G08, G12, G29 | Comandos B7, B8, B9, BB, BF | Upload e acionamento no serviço |
| **G31** | M6 | Medição física e comprovação de reprodução | P1 | Pendente | G30, Bancada | Sincronismo, repetição e limites | Medição elétrica |
| **G32** | M7 | Salvar/restaurar sessões e preferências | P1 | Pendente | G09, G12 | Configurações persistentes JSON | Restauração fiel de estado |
| **G33** | M7 | Exportar imagens, impressão e relatórios | P1 | Pendente | G34, G19, G20, G25 | PDF/PNG/CSV de relatório técnico | Emissão de relatórios completos |
| **G34** | M7 | Consolidação da UI Desktop e Touch (Qt Quick) | P1 | Pendente | G11, G12 | Layout 800x480, 1024x600, desktop | Usabilidade de toque e desktop |
| **G35** | M7 | Idiomas (pt_BR, en_US), contraste e estilo | P2 | Pendente | G32, G34 | Internacionalização e temas | Acessibilidade completa |
| **G36** | M8 | Medição de desempenho baseline e profiling | P0/P1 | Pendente | G01 | CPU, RAM, framerate, latência | Baseline quantitativo |
| **G37** | M8 | Otimização de gargalos medidos | P1 | Pendente | G36, G11, G15, G18 | Redução de cópias, scene graph | Metas P95 atingidas |
| **G38** | M8 | Portabilidade USB (Linux, Windows, Raspberry Pi) | P1 | Pendente | G01, G12 | Regras udev, WinUSB, hotplug | Diagnóstico de conexão portátil |
| **G39** | M8 | Empacotamento, CI e documentação | P1 | Pendente | G32, G34, G35, G38 | Pacotes instaladores e docs finais | Release candidate |
| **G40** | M9 | Auditoria de paridade e revisão end-to-end | P1 | Pendente | Todas | Testes de aceitação integrados 1..16 | Conclusão e entrega |

---

## Log de Execução e Evidências

### [2026-11-23] G01: Reconciliação do Checkout e Validação
- **Checkout:** Branch `main` em `0f7873b18dc0b770506a3668f5ee0d643fa5a7b2`.
- **Estado Inicial:** Submódulo `vendor/googletest` restaurado para estado limpo. Arquivos untracked inventariados (`Hantek1008_Manual.pdf`, capturas PCAPNG, arquivos SQU).
- **Compilação:** Recompilação incremental completa (73 alvos) com Ninja e GCC MinGW64.
- **Testes CTest:** 18/18 testes passaram (100% de sucesso em 34.88s).
- **Achados Confirmados:**
  1. `include/hantek/dsp/measurements.hpp`: `pre_meas` em rampa monotônica crescente/decrescente requer revisão para isolar o menor vale verdadeiro.
  2. `include/hantek/service/acquisition.hpp`: `Preview::publish` e `read` truncam amostras no início do lote (`std::min(source.size(), measurement_points)`), cortando pulsos curtos no meio ou fim da janela de 4000 pontos.
  3. Disparo Single ainda não integrado no daemon de serviço USB.
  4. Formato de gravação LSREC pronto para receber marcadores de integridade e trailer de fechamento.
- **Critério de Aceite G01:** Cumprido integralmente.

### [2026-11-23] G02: Inventário do Aplicativo Original e Matriz de Paridade
- **Inventário:** Mapeamento completo dos executáveis (`Scope.exe`, `UNWISE.EXE`), DLLs (`HTNTLVDll.dll`, `MeasDll.dll`, `HTFFTDll.dll`, `HTDisplayDll.dll`, etc.), drivers Win10/Others, catálogo automotivo (87 arquivos `.amr`), padrões do gerador (`.squ`), configurações (`Default.set`) e localização (`Lan_English.lug`, `Lan_German.lug`, `Lan_Chinese.lug`).
- **Manifesto Criptográfico:** Gerado SHA-256 e tamanhos em `docs/reverse-engineering/binary-inventory.md`.
- **Matriz de Paridade:** Criado `docs/parity/feature-matrix.md` com 60 identificadores de comportamento, agrupados por:
  - Aquisição e Hardware (PAR-ACQ-01 a 17)
  - Medições Paramétricas (PAR-DSP-01 a 20)
  - FFT, Matemática, X-Y e Cursores (PAR-TOOL-01 a 11)
  - Datalogging e Formatos (PAR-REC-01 a 09)
  - Aplicações Automotivas (PAR-AUTO-01 a 08)
  - Gerador Digital (PAR-GEN-01 a 07)
  - Interface Desktop e Toque (PAR-UI-01 a 06)
  - Desempenho e Sistema (PAR-SYS-01 a 06)
- **Subtarefas identificadas:** `G12.1` vinculada para Autoset; confirmação de hardware DC-only e formato SQU 2926 bytes (46 bytes header + 2880 bytes buffer para 1440 pontos).
- **Critério de Aceite G02:** Cumprido integralmente.

### [2026-11-23] G03: Revalidação de Projetos de Referência e Procedência
- **Fontes Fixadas:** Registrados commits exatos (vk4tmz/hantek-1008c `23d4c23`, vk4tmz/libsigrok PR #301 `cc935c7`, mfg92/hantek1008py `302e45a`, vk4tmz/pulseview PR #132 `a0f5852`).
- **Análise Comparativa:** Construída tabela sistemática em `docs/reverse-engineering/compatibility-matrix.md` confrontando tratamento de canais ímpares, keepalive `F3`, modos Roll e Scan, gerador digital (evidência do erro de hantek1008py limitando a 62 bytes enquanto a DLL oficial transmite N/62 blocos) e armazenamento contínuo.
- **Avaliação PulseView:** Mapeadas lições de mipmapping e sessões desacopladas para aplicação em G11/G18, contrastando a GUI em Qt Quick sensível ao toque contra a GUI legada em Qt Widgets.
- **Retificação de Alegações:** Ajustadas declarações de calibração fina, gerador físico e modo Single para refletir fielmente o status real de integração.
- **Critério de Aceite G03:** Cumprido integralmente.

### [2026-11-23] G04: Fluxo Reproduzível no Ghidra
- **Ambiente Ghidra:** Ghidra 12.2_PUBLIC (`C:\ghidra_12.2_PUBLIC`) e OpenJDK 25.0.3 64-bit.
- **Scripts Desenvolvidos:**
  - `tools/reverse_engineering/ghidra/ExportFunctionsAndXrefs.java`: Script Java headless que enumera funções, pontos de entrada, chamadores, chamados, e hash SHA-256 em JSON estruturado com monitoramento de cancelamento.
  - `tools/reverse_engineering/ghidra/run_headless_analysis.ps1`: Automação PowerShell com criação de projeto temporário, opções `-import`, `-postScript`, `-readOnly`.
  - `tools/reverse_engineering/ghidra/README.md`: Instruções completas de execução e mapeamento de RVAs investigadas.
- **Execução e Validação:** Analisado `MeasDll.dll` com sucesso (222 funções exportadas, JSON gerado e conferido via script de integridade).
- **Critério de Aceite G04:** Cumprido integralmente.

### [2026-11-23] G06: Especificação de Formatos Legados e Configurações
- **Engenharia Reversa dos Formatos Proprietários:**
  - **SQU (Gerador de Sinais):** Descompilado em `Scope.exe` (`FUN_004589d0`, `FUN_00458bf0`). Formato de tamanho fixo estrito de exatamente 2.926 bytes: 46 bytes de cabeçalho (16B mágica UTF-16LE `L"HTK-DSO\0"`, 8B `double` passo em microssegundos, 2B trilhas=8, 4B pontos 1..1440, 16B zeros de alinhamento) + 2.880 bytes de amostras (1.440 palavras de 16 bits, mapeando D0..D7 no byte inferior).
  - **RFC (Curvas de Referência):** Descompilado em `0x004619c0`, `0x004626d0` (leitura) e `0x00442e80` (gravação). Cabeçalho de 8 bytes (`uint32_t num_points`, `uint16_t volt_div`, `uint16_t zero_pos`) seguido por `num_points * sizeof(int16_t)` amostras brutas de contagem ADC (negadas em caso de canal invertido).
  - **SET (Configurações / `Default.set`):** Analisado arquivo original de 3.074 bytes. Cabeçalho de 16B UTF-16LE `L"HTK-DSO\0"` seguido por 20B de parâmetros legados de rede (`192.168.1.20`) e 3.038B serializando a estrutura MFC com divisão de tensão, base de tempo, acoplamentos e cursores.
  - **DFR/DRC (Datalogger Legado):** Descompiladas rotinas do diálogo `CRecordDlg` (`0x00420b90` a `0x00420fc0`), identificando segmentação temporal indexada (`.%ld`) que foi superada pelo formato moderno `LSREC v1/v2` do LibreScope.
  - **Exportação TSV / CSV / XLS / DOC:** Descompilação das rotinas `0x004630f0` e `0x00462b90` provou que `.xls` e `.doc` são gerados via `CStdioFile::WriteString` como arquivos de texto tabulado (TSV) com cabeçalhos `#CHANNEL:`, `#CLOCK=`, `#SIZE=`, `#PROBE=`, `#VOLTDIV=`, `#UNITS:`.
- **Implementação C++23 no LibreScope1008C:**
  - `include/hantek/storage/squ_format.hpp`: leitor e escritor seguro com `std::expected` e semântica de bits por trilha.
  - `include/hantek/storage/rfc_format.hpp`: leitor e escritor RFC com validação estrita de limites.
  - `include/hantek/storage/legacy_tsv_export.hpp`: exportador de canal individual e multicanal compatível com Scope.exe.
  - `docs/reverse-engineering/legacy-formats.md`: especificação técnica e binária completa de todos os formatos.
- **Suíte de Testes Automatizada:**
  - `tests/test_legacy_formats.cpp`: 6 casos de teste cobrindo leitura de arquivos SQU reais (`hantek_save_generator_screen.squ`, `teste3.squ`, `teste4.squ`), round-trip de SQU e RFC, injeção de corrupção e truncamento, e exportação TSV/CSV.
  - Registrado no CTest (`TestLegacyFormats`), 100% aprovado (20/20 testes passando no build completo).
- **Critério de Aceite G06:** Cumprido integralmente.

### [2026-11-23] G07: Resolução de Dúvidas de Protocolo e Calibração
- **Engenharia Reversa da Calibração na EEPROM:**
  - **Tabela de Zero / Offset (128 bytes / 64 palavras little-endian):**
    - Lida via opcodes `0xB5` (Banco 1, 64B) e `0xB6` (Banco 2, 64B).
    - Gravada via opcodes `0xB1`, `0xB2`, `0xB3`, `0xB4` (32 bytes cada, aguardando eco de 1 byte).
    - Desmontagem de `Scope.exe` (`0x004396D1` e `0x004378D0`) comprovou que as 64 palavras representam 8 grupos de 8 canais:
      - Grupo 0 (palavras 0..7): Offset para Range 0 (GND / 0V), nominal 2048.
      - Grupo 1 (palavras 8..15): Offset para Range 1 ($\pm 400\text{ mV}$), real ~1890-1930.
      - Grupo 2 (palavras 16..23): Offset para Range 2 ($\pm 2.5\text{ V}$), real ~1930-1960.
      - Grupo 3 (palavras 24..31): Offset para Range 3 ($\pm 20\text{ V}$), real ~1995-2015.
      - Grupo 4 (palavras 32..39): Divisor Range 0 (nominal 1028).
      - Grupo 5 (palavras 40..47): Divisores Range 1 (~170-186).
      - Grupo 6 (palavras 48..55): Divisores Range 2 (~139-148).
      - Grupo 7 (palavras 56..63): Divisores Range 3 (~504-507 contra nominal 513, corrigindo tolerância de resistores).
    - Fórmula de ganho em `Scope.exe` (`0x004378D0`):
      $G = 1028.0 / D$ (Range 0), $G = 205.2 / D$ (Range 2), $G = 513.0 / D$ (Range 1 e 3).
  - **Tabela de Amplitude / Ganho (184 bytes / 92 palavras little-endian):**
    - Lida via opcodes `0xF7` (64B / 32 palavras), `0xF8` (64B / 32 palavras) e `0xFA` (56B / 28 palavras).
    - Gravada via `0xF1` (63B), `0xF2` (63B) e `0xF9` (58B).
    - Desmontagem em `HTNTLVDll.dll:dsoGetAmpCalData` (`0x10003D60`): calibração de amplitude biponto ($\Delta = \text{high} - \text{low}$, $G = 1028.0/\Delta$ para grupo 0 e $513.0/\Delta$ para demais grupos).
  - **Telemetria de Temperatura e Microcontrolador:**
    - `0xE5`: Palavra de temperatura de calibração de fábrica (ex.: 1764).
    - `0xE4 01` + `0xE6 01`: Leitura de 5 palavras ADC do termistor interno do microcontrolador ARM.
      $V_{\text{sense}} = (\overline{\text{ADC}} \times 3.3) / 4095.0$; $T (^\circ\text{C}) = (1.42 - V_{\text{sense}}) / 0.00435 + 15.0$.
    - `0xE9`: Consulta de versão de firmware ARM (retorna `[major, minor]`, e.g. `[1, 9]`).
- **Implementação C++23 e Integração:**
  - Criado `include/hantek/protocol/calibration.hpp` com `ZeroCalibrationTable`, `AmplitudeCalibrationTable`, `ParsedCalibration`, salvaguardas para EEPROM corrompida (fallback para 2048) e codificadores de escrita `encode_write_zero_cal_chunk` e `encode_write_amp_cal_chunk`.
  - Atualizado `include/hantek/protocol/commands.hpp` com opcodes de escrita (`0xB1`..`0xB4`, `0xF1`, `0xF2`, `0xF9`).
  - Documentação expandida em `docs/reverse-engineering/usb-protocol.md` com diagramas mermaid da cadeia de comandos e seções detalhadas de calibração.
- **Suíte de Testes e Validação:**
  - Criado `tests/test_calibration.cpp` cobrindo 7 conjuntos de validação: calibração nominal padrão, dados reais capturados do hardware físico (`.work/driver-backup/diagnostic-reads.json`), salvaguarda de proteção contra EEPROM corrompida, calibração de amplitude biponto, conversão física completa com atenuação de ponta, decodificação de temperatura/ARM e codificadores de comandos de escrita.
  - CTest executado em `build_qt6_official`: **21/21 testes passaram (100% de sucesso)**.
- **Critério de Aceite G07:** Cumprido integralmente.

### [2026-11-23] G08: Protocolo, Memória e Relógio do Gerador
- **Engenharia Reversa e Decompilação:**
  - Auditados `HTNTLVDll.dll` e `Scope.exe` com Ghidra e REA para todas as funções do gerador: `dsoSetGeneratorOutput` (`0x10006AD0`), `dsoSetGeneratorTimeUS` (`0x10006B90`), `dsoSetIOEnableProgram` (`0x100072B0`), `dsoSaveToDevice` (`0x10005AF0`), `dsoHTMiniFlash` (`0x10004630`).
  - Mapeamento e reconciliação dos opcodes:
    - `0xB7`: Seleção de slot do gerador (`[0xB7, slot]`).
    - `0xBB`: Habilitação e contagem de trilhas (`[0xBB, tracks, enable]`).
    - `0xB9`: Configuração de timer/passo (`[0xB9, flag, ticks_le32]`). Modo 1 ($\ge 20\,\mu\text{s}$): $24 \times t_{\text{pos}}$; Modo 2 ($< 20\,\mu\text{s}$): $12 \times t_{\text{pos}} - \text{correção}$.
    - `0xBF`: Comprimento da tabela (`[0xBF, len_le16]`).
    - `0xB8`: Transferência de blocos de 64 bytes (`[0xB8, chunk_idx_1based, data_62b]`).
    - `0xBA`: Leitura de retorno (readback) da tabela gravada em blocos de 64B.
    - `0xBC`: Habilitação de programação de I/O.
    - `0xEA`: Persistência de velocidade no hardware (`Save Speed to device`).
- **Resolução das Perguntas Chave da Missão:**
  - *Quanto cabe no padrão confirmado:* 1.440 posições (tabela do editor do Scope e limite em `CHard`). Fragmentado em 24 blocos `0xB8` ($23 \times 62 + 14 = 1.440$ posições úteis). Confirmado com tráfego USB em firmware ARM 1.9 com transferências de 40, 300 e 1.440 posições.
  - *Memória física do dispositivo:* Microcontrolador STM32F103C8T6 com 20 KiB de SRAM e 64 KiB de Flash. O buffer de 1.440 bytes alocado na SRAM do MCU consome ~1,4 KiB (~7% da SRAM).
  - *Por quanto tempo toca:* $T_{\text{pattern}} = N \times t_{\text{pos}}$, onde $N \in [1, 1440]$ e $t_{\text{pos}} \in [1, 30.000.000]\,\mu\text{s}$. Modelo automotivo 720° (2 voltas): $t_{\text{pos}} = \min(30.000.000, 120.000.000 / (N \times \text{RPM}))$.
  - *Como repete:* O padrão é repetido autonomamente em loop contínuo pelo timer de hardware e DMA acoplado aos GPIOs do STM32, sem qualquer necessidade de streaming pelo USB. Aquisições concorrentes (`A4`, `A5`) operam em paralelo sem interrupção da saída.
- **Implementação C++23 e Testes:**
  - Encoders e decoders completos em `include/hantek/protocol/digital_pattern.hpp` e `include/hantek/protocol/commands.hpp`.
  - Adicionadas funções utilitárias bidirecionais de conversão de frequência/período `calculate_frequency_from_period` e `calculate_step_us_from_frequency`.
  - Testes unitários expandidos em `tests/test_protocol.cpp` cobrindo todos os opcodes, padrões assimétricos (3 posições, verificação de padding e ordenação de bits D0..D7), limites e roundtrip.
  - Especificação completa consolidada na Seção 11 de `docs/reverse-engineering/generator.md`.
  - CTest em `build_qt6_official`: **21/21 testes passando (100%)**.
- **Critério de Aceite G08:** Cumprido integralmente.

### [2026-11-23] G09: Unificar Amostras, Unidades, Tempo e Validade
- **Especificação Arquitetural e Contrato Comum:**
  - Criado `docs/architecture/unified-sample-contract.md` formalizando o contrato de dados único e comum para USB, simulação, arquivos de gravação (LSREC v1/v2, AMR, CSV), canais de referência (RFC) e canais matemáticos (FFT, álgebra).
  - Definidos os enums em `include/hantek/core/types.hpp`:
    - `SignalSource`: `UsbHardware`, `Simulated`, `RecordingReplay`, `ReferenceTrace`, `MathChannel`.
    - `TimeQuality`: `HardwareClock`, `HostMonotonic`, `InterpolatedOrInferred`, `Unknown`.
    - `PhysicalUnit`: `Volts`, `Millivolts`, `Amperes`, `Milliamperes`, `Celsius`, `Hertz`, `Seconds`, `RawCounts`, `Unitless`.
- **Evolução do `SampleBatch` e `ChannelTransform`:**
  - Atualizado `include/hantek/core/samples.hpp` com a nova estrutura `ChannelTransform` separando estritamente:
    - Ganho e offset de calibração EEPROM (`cal_gain`, `cal_zero`, `cal_offset`).
    - Resolução nominal de estágio analógico (`v_per_lsb`).
    - Fator de ponta atenuadora ou transdutor (`probe_attenuation`, ex: 1X, 10X, 20:1, CC-65 100 A/V).
    - Parâmetros estritamente visuais da interface (`display_offset_div`, `display_v_per_div`, `display_time_offset_s`).
  - Amostras físicas calculadas com `raw_to_physical` e reversíveis com `physical_to_raw`.
  - Inclusão em `SampleBatch` de `session_id`, `source`, `configuration_segment_id`, `time_quality`, `utc_anchor_ns`, `host_arrival_ns`, `trigger_sample_index`, `channel_skew_ns`, `has_discontinuity` e `gap_duration_ns`.
  - Inclusão de `freq_valid` em `ChannelStatistics`: quando a taxa é desconhecida (`TimeQuality::Unknown` ou $\le 0$), cálculos de frequência/tempo são invalidados (`estimated_freq_hz = 0`, `freq_valid = false`).
  - Garantia de não-invenção de dados: lacunas entre blocos são registradas explicitamente sem preenchimento artificial.
- **Suíte de Testes e Validação:**
  - Criado `tests/test_sample_contract.cpp` cobrindo 6 baterias de testes: origens e formatação; qualidade temporal e bloqueio de medidas com taxa desconhecida; invariância estrita de medidas físicas sob mudanças de zoom/pan/V_div; representação explícita de gaps; transdutor CC-65 e conversão para Amperes com roundtrip; índice de trigger e skew intercanal.
  - Integrado ao `CMakeLists.txt` como `TestSampleContract`.
  - CTest em `build_qt6_official`: **22/22 testes passando (100% de sucesso)**.
- **Critério de Aceite G09:** Cumprido integralmente.

### [2026-11-23] G11: Janela Inteira e Preservação de Eventos Curtos no Preview
- **Diagnóstico da Limitação Original:**
  - O daemon e a classe `Preview` (`include/hantek/service/acquisition.hpp` e `src/service/local_server.cpp`) truncavam o buffer exibido para os primeiros 512 pontos (`std::min(channel.size(), 512)`), descartando 87,2% da janela física de 4.000 pontos do Hantek 1008C.
  - Qualquer transiente, falha, pulso ou disparo ocorrido além da amostra 512 era completamente invisível na tela.
  - A renderização em `WaveformSceneGraphItem` emitia vértices na ordem fixa `(min, max)` em todos os pixels, causando reversões de fase e artefatos de serrilhado/zig-zag reverso em bordas de descida.
- **Implementações Corretivas em C++23:**
  - **Módulo de Decimação por Envelope Min/Max (`include/hantek/dsp/decimation.hpp`):**
    - `decimate_min_max_envelope`: divide qualquer janela de $N$ amostras em $B = \text{target\_points} / 2$ baldes cronológicos contíguos sem sobreposição e sem lacunas (cobertura temporal de 100%).
    - Detecção de picos preserva ordem cronológica estrita: se $idx_{\min} \le idx_{\max}$, emite `(min, max)`; se $idx_{\max} < idx_{\min}$, emite `(max, min)`. Elimina pulos de fase e mantém transientes e degraus fiéis à direção original do sinal.
    - Preserva transição suave 1:1: quando $N \le \text{target\_points}$, emite amostras originais ponto a ponto sem perda de fidelidade.
    - `decimated_sample_rate`: calcula a taxa efetiva de exibição preservando identicamente o span temporal $T = (N - 1) / f_s$.
    - `decimate_sample_batch`: decima lotes completos `SampleBatch`, recalculando posições proporcionais de `trigger_sample_index`.
  - **Atualização da Classe `Preview` e Serviço Local (`include/hantek/service/acquisition.hpp` e `src/service/local_server.cpp`):**
    - `Preview::publish` armazena a totalidade dos pontos até `measurement_points` (4.000 pontos).
    - `local_server.cpp`: preserva `sample_rate_hz` de hardware (ex: 200 kHz) para medições precisas de frequência e protocolo, ao mesmo tempo em que calcula o envelope de 512 pontos cobrindo integralmente o buffer de 4.000 pontos e fornece `display_sample_rate_hz` para mapeamento exato da base de tempo.
    - `OscilloscopeController`: calcula `time_span_seconds()` e `getChannelTimeSpan(ch)` considerando a taxa efetiva de exibição, exibindo a totalidade da janela física configurada (ex: 20 ms a 200 kSa/s).
  - **Atualização do Scene Graph (`qml/waveform_scenegraph_item.cpp`):**
    - Ordenação cronológica de extremos em `build_channel_geometry`, prevenindo pulos de fase no traçado de polilinhas da GPU.
- **Suíte de Testes e Validação:**
  - Criado `tests/test_preview_envelope.cpp` com 6 baterias de testes:
    1. Preservação de pulso unitário (+8,5 V e -4,2 V) em 14 posições distribuídas pelo buffer de 4.000 pontos (índices 0, 1, 15, 255, 511, 512, 1000, 1999, 2000, 2999, 3000, 3984, 3998, 3999). Comprovação de que pulsos após o antigo corte de 512 pontos permanecem 100% visíveis.
    2. Preservação integral do span temporal sob diferentes taxas e tamanhos de janela.
    3. Garantia de ordenação cronológica de extremos em rampas crescentes e decrescentes.
    4. Transição suave 1:1 para janelas curtas.
    5. Integração com `decimate_sample_batch` e escalonamento de trigger.
    6. Integração fim a fim com a classe `Preview`.
  - Integrado ao `CMakeLists.txt` como `TestPreviewEnvelope`.
  - CTest em `build_qt6_official`: **24/24 testes passando (100% de sucesso)**.
- **Critério de Aceite G11:** Cumprido integralmente.

### [2026-11-24] G12: Máquina de Estados de Aquisição, Modo Single e Gravação Opcional
- **Máquina de Estados Unificada da Aquisição (`include/hantek/service/acquisition.hpp`):**
  - Implementado enum de estados explícitos em `Preview::State`: `Disconnected`, `Ready`, `Configuring`, `Armed`, `Acquiring`, `Stopping`, `Completed`, `Error`.
  - Adicionadas propriedades atômicas e métodos thread-safe: `get_state()`, `set_state()`, `state_to_string()`, `is_single`, `single_acquisitions_completed`, `record_enabled`.
  - Tratamento de transições de ciclo de vida: `Ready` $\to$ `Configuring` $\to$ `Armed` (em Single ou Trigger Normal) $\to$ `Acquiring` $\to$ `Completed` ou `Stopping` $\to$ `Ready`.
- **Desacoplamento de Gravação em Disco e Modo Preview-Only:**
  - Adicionadas opções `--no-record` e `--preview-only` em `tools/librescope_acqd.cpp`.
  - Na ausência de gravação, `CaptureWriter` e I/O de disco são ignorados, eliminando sobrecarga e arquivos indesejados (`preview->recording = false`, telemetria reporta `recording: false` e `file: ""`).
- **Modo Single-Shot Fim a Fim (Hardware Simulado e Daemon):**
  - Adicionado suporte a `set_single_shot(true)` e `is_single_shot()` em `SimulatedDevice`. O loop de aquisição gera exatamente 1 lote (4.000 pontos) e encerra o worker de forma limpa.
  - No daemon `librescope_acqd`, a flag `--single` arma o disparo único, computa 1 bloco, atualiza o preview, incrementa `single_acquisitions_completed`, transiciona o estado para `Completed` e invoca `request_stop()` sem loops residuais.
  - Correção de encerramento prematuro vs intencional: distinção entre falhas abruptas e paradas intencionais (`intentional_stop`), prevenindo falso erro de dispositivo quando a aquisição única é completada.
- **Controle pelo Servidor Local e QML Presentation Controller:**
  - Em `src/service/local_server.cpp`:
    - Adicionado suporte a operações `arm_single`, `cancel`, `reconnect`, `start` (com parâmetros `single` e `record`), e `configure`.
    - Respostas IPC incluem `acquisition_state`, `recording`, `single`, `file` e parâmetros efetivos mantendo retrocompatibilidade com clientes legados.
  - Em `include/hantek/presentation/oscilloscope_controller.hpp` e `src/presentation/oscilloscope_controller.cpp`:
    - Adicionadas propriedades QML `acquisitionState` e `isRecording`, sinais de notificação `acquisitionStateChanged`, `recordingChanged`, e método `cancelAcquisition()`.
    - `single()` atualizado para armar single-shot no dispositivo simulado (modo 0) ou enviar comando IPC `arm_single` ao daemon (modo 2).
- **Suíte de Testes Automatizada:**
  - Criado `tests/test_acquisition_state_machine.cpp` cobrindo 5 baterias de testes:
    1. `test_simulated_device_single_shot`: disparo de 1 lote e auto-finalização no backend simulado.
    2. `test_preview_state_transitions`: verificação de todas as transições e serialização textual de estados.
    3. `test_run_acquisition_single_mode`: execução de `run_acquisition` com `--single`, captura de 1 janela completa de 512 pontos decimados e transição para `Completed`.
    4. `test_run_acquisition_preview_only_no_record`: aquisição funcional sem gravação em disco.
    5. `test_acquisition_cancellation`: interrupção e cancelamento imediato via `std::stop_token` sem execução residual.
  - Integrado ao `CMakeLists.txt` como `TestAcquisitionStateMachine`.
  - CTest em `build_qt6_official`: **25/25 testes passando (100% de sucesso)**.
- **Critério de Aceite G12:** Cumprido integralmente.







