# Roadmap de Reconstrução em C++23 para Linux
## Projeto Hantek 1008C Native Linux Re-architecture

### 1. Visão Arquitetural

A implementação Linux visa modernidade, alta performance, baixo acoplamento e conformidade estrita com o padrão **C++23**.

```text
Hantek1008C-Linux
├── CMakeLists.txt              # Sistema de compilação CMake 3.20+ com CTest
├── include/
│   └── hantek/
│       ├── core/
│       │   ├── errors.hpp      # DeviceError enum e utilitários
│       │   ├── types.hpp       # VoltageRange, SampleRateCode, Trigger, ChannelConfig
│       │   ├── samples.hpp     # RawSample (12-bit), VoltageSample, SampleBatch, ChannelStatistics
│       │   ├── device.hpp      # Interface abstrata pura IDevice
│       │   ├── amr_parser.hpp  # Parser zero-copy com validação de integridade
│       │   └── amr_writer.hpp  # Serializador e gravador de arquivos .amr (round-trip)
│       ├── backends/
│       │   ├── simulated_device.hpp # Backend sintético e replay de capturas reais
│       │   ├── usb_transport.hpp    # Wrapper RAII para libusb-1.0
│       │   └── usb_device.hpp       # Implementação física com injeção de dependência
│       ├── protocol/
│       │   ├── commands.hpp    # Enum class fortemente tipado de 24+ opcodes
│       │   ├── packets.hpp     # Encoders, decoders e deinterleavers
│       │   └── transport.hpp   # Interface ITransport e MockTransport
│       ├── dsp/
│       │   └── measurements.hpp # SignalProcessor (Duty Cycle, Pulse Width, Trigger, Decimação)
│       └── automotive/
│           └── preset_database.hpp  # Catálogo de presets automotivos com mapeamento AMR
├── src/
│   ├── backends/
│   │   ├── simulated_device.cpp
│   │   ├── usb_compat.cpp   # Shim de compatibilidade MSVCRT/UCRT para MinGW
│   │   └── usb_device.cpp
│   └── automotive/
│       └── preset_database.cpp
├── tools/
│   ├── amr_validator.cpp    # Validador e inspecionador de arquivos AMR
│   └── hantek_cli.cpp       # CLI polimórfica (sim, replay, usb) com sparklines e CSV
├── tests/
│   ├── test_amr_parser.cpp          # 12 testes de parsing e round-trip
│   ├── test_simulated_device.cpp    # 4 testes de ciclo de vida e concorrência
│   ├── test_protocol.cpp            # 9 testes de encoders e desentrelaçamento
│   ├── test_automotive_presets.cpp  # 3 testes de integridade do catálogo
│   ├── test_dsp.cpp                 # 4 testes de medições e DSP
│   ├── test_usb_device.cpp          # 1 teste de handshake USB com MockTransport
│   ├── gtest_main.cpp               # Suíte completa integrada com GoogleTest
│   └── run_all_tests.py             # Orquestrador automatizado em Python
├── docs/reverse-engineering/        # 14 documentos técnicos detalhados
└── vendor/
    └── googletest/                  # Framework GoogleTest integrado
```

---

### 2. Fases de Implementação Incremental

#### Fase 1: Fundação de Dados e Validador AMR (Concluída - 100%)
- [x] Engenharia reversa da estrutura do formato `.amr` (`HTK-DSO-AM` e `HTK-NEW-AM`).
- [x] Implementação de parser robusto em C++23 com `std::span` e `std::expected` (`include/hantek/core/amr_parser.hpp`).
- [x] Implementação do serializador e gravador bidirecional `AmrWriter` (`include/hantek/core/amr_writer.hpp`).
- [x] Validação bit a bit em todos os 87 arquivos da biblioteca automotiva original.
- [x] Suíte de testes unitários automatizados com 12 casos de teste (`tests/test_amr_parser.cpp`).

#### Fase 2: Backend de Simulação e Reprodução de Capturas (Concluída - 100%)
- [x] Implementação de `SimulatedDevice` (`include/hantek/backends/simulated_device.hpp` e `src/backends/simulated_device.cpp`).
- [x] Suporte duplo: gerador matemático multicanal sintético (senoide, quadrada, triangular, dente-de-serra, pulso, ruído) e replay em streaming de capturas `.amr`.
- [x] Concorrência moderna C++23 com `std::jthread`, `std::stop_token` e atomics com zero deadlocks.
- [x] Suíte de testes unitários de simulação (`tests/test_simulated_device.cpp`).

#### Fase 3: Camada de Processamento Digital de Sinal (DSP) e Medições (Concluída - 100%)
- [x] Estrutura de métricas analógicas `ChannelStatistics` em `include/hantek/core/samples.hpp`.
- [x] Cálculo vetorizado de Vmin, Vmax, Vpp, Vmédio e Vrms por canal.
- [x] Algoritmo de estimativa de frequência por detecção de borda com histerese.
- [x] Processador de sinais avançado `SignalProcessor` (`include/hantek/dsp/measurements.hpp`):
  - [x] Medição de ciclo de trabalho (Duty Cycle %) e largura de pulso (Pulse Width em $\mu$s).
  - [x] Detecção de disparo por software (`detect_trigger_edge`) com interpolação de sub-amostra.
  - [x] Algoritmos de decimação por média de bloco e interpolação linear para renderização gráfica.
- [x] Suíte de testes unitários de DSP (`tests/test_dsp.cpp`).

#### Fase 4: Protocolo USB, Decodificação e Mock Transport (Concluída - 100%)
- [x] Implementação type-safe de construtores de pacotes em `include/hantek/protocol/packets.hpp`.
- [x] Lógica estrita de arredondamento de canais físicos ímpares e descarte de dummy lanes no hardware.
- [x] Desentrelaçamento de dados nos modos Triggered e Roll.
- [x] Interface `ITransport` e implementação `MockTransport` para testes sem hardware físico.
- [x] Implementação de `UsbTransport` e `UsbDevice` integrados com `libusb-1.0`.
- [x] Shim de compatibilidade `usb_compat.cpp` para linking estático robusto em ambientes MinGW/UCRT.
- [x] Suíte de testes de protocolo e handshake (`tests/test_protocol.cpp` e `tests/test_usb_device.cpp`).

#### Fase 5: Ferramenta de Linha de Comando Polimórfica (CLI) (Concluída - 100%)
- [x] Implementação de `tools/hantek_cli.cpp` com suporte a `--mode sim`, `--mode replay` e `--mode usb`.
- [x] Renderização de sparklines ASCII ao vivo no terminal para visualização imediata da forma de onda.
- [x] Tabela de métricas elétricas em tempo real.
- [x] Exportação de capturas multicanal para arquivos CSV (`--export-csv`).
- [x] Executável compilado estaticamente e testado em todos os modos.

#### Fase 6: Diagnóstico Automotivo Especializado (Concluída - 100%)
- [x] Catalogação e estruturação da base de conhecimento automotivo (`include/hantek/automotive/preset_database.hpp`).
- [x] Mapeamento de 13+ diagnósticos automotivos essenciais para os arquivos `.amr` reais da biblioteca.
- [x] Métodos de consulta por categoria (Ignição, Injeção, Sensores, Barramento CAN, Atuadores) e por identificador único.
- [x] Carregamento e validação automática de formas de onda de referência (`load_reference_waveform`).
- [x] Suíte de testes unitários de presets automotivos (`tests/test_automotive_presets.cpp`).

#### Fase 7: Suíte GoogleTest e Sistema de Build Moderno CMake (Concluída - 100%)
- [x] Integração completa da biblioteca GoogleTest (`vendor/googletest/`) com suíte abrangente (`tests/gtest_main.cpp`).
- [x] Criação de `CMakeLists.txt` moderno com CTest, bibliotecas estáticas (`hantek_core`, `hantek_usb`), alvos de compilação e flags estáticas.
- [x] Execução de 100% de sucesso nos 7 alvos de teste via CTest (`ctest --test-dir build`).
- [x] Execução de 100% de sucesso no orquestrador automatizado em Python (`python tests/run_all_tests.py`).

#### Fase 8: Interface Gráfica Moderna (Qt 6 / QML / C++23) (Planejada para etapa futura)
- [ ] Gráfico osciloscópico de alta taxa de quadros (60+ FPS) com aceleração gráfica (OpenGL / Vulkan).
- [ ] Painel lateral automotivo com seleção direta de veículos/sistemas baseado no `PresetDatabase`.
- [ ] Visualização em overlay da forma de onda de referência automotiva sobre o sinal adquirido em tempo real.
- [ ] Controles de gerador de funções e testes de atuadores com interface dedicada.
