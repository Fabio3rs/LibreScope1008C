# Roadmap de Reconstrução em C++23 para Linux

## 1. Visão Arquitetural

A implementação Linux visa modernidade, alta performance, baixo acoplamento e conformidade estrita com o padrão **C++23**.

```text
Hantek1008C-Linux
├── CMakeLists.txt
├── include/
│   └── hantek/
│       ├── core/
│       │   ├── types.hpp
│       │   ├── amr_parser.hpp
│       │   └── ring_buffer.hpp
│       ├── device/
│       │   ├── usb_transport.hpp
│       │   ├── libusb_backend.hpp
│       │   ├── simulated_backend.hpp
│       │   └── protocol_commands.hpp
│       ├── dsp/
│       │   ├── calibration.hpp
│       │   ├── measurements.hpp
│       │   ├── soft_trigger.hpp
│       │   └── fft_processor.hpp
│       └── automotive/
│           ├── preset_database.hpp
│           └── ignition_analyzer.hpp
├── src/
│   ├── core/
│   ├── device/
│   ├── dsp/
│   ├── automotive/
│   └── main.cpp (CLI)
├── tests/
│   ├── test_amr_parser.cpp
│   ├── test_usb_protocol.cpp
│   ├── test_dsp_measurements.cpp
│   └── test_simulated_backend.cpp
└── ui/ (Qt 6 - Etapa posterior)
```

---

## 2. Fases de Implementação Incremental

### Fase 1: Fundação de Dados e Validador AMR (Concluída)
- [x] Engenharia reversa da estrutura do formato `.amr`.
- [x] Implementação de parser robusto em C++23 com `std::span` e `std::expected`.
- [x] Testes de leitura dos 87 arquivos do banco de dados automotivo original (86/86 válidos, 1 legado JWWD).
- [x] Suíte de testes unitários automatizados com 11 casos de teste (`tests/test_amr_parser.cpp`).

### Fase 2: Backend de Simulação e Reprodução de Capturas (Concluída)
- [x] Implementação de `SimulatedDevice` (`include/hantek/backends/simulated_device.hpp` e `src/backends/simulated_device.cpp`).
- [x] Suporte duplo: gerador matemático multicanal sintético (senoide, quadrada, triangular, dente-de-serra, pulso, ruído) e replay em streaming de capturas `.amr`.
- [x] Concorrência moderna C++23 com `std::jthread`, `std::stop_token` e atomics com zero deadlocks.
- [x] Suíte de testes unitários de simulação (`tests/test_simulated_device.cpp`).

### Fase 3: Camada de Processamento de Sinal e Medições (Concluída)
- [x] Estrutura de métricas analógicas `ChannelStatistics` em `include/hantek/core/samples.hpp`.
- [x] Cálculo vetorizado de Vmin, Vmax, Vpp, Vmédio e Vrms por canal.
- [x] Algoritmo de estimativa de frequência por detecção de borda com histerese de 10% de amplitude.
- [x] Conversão ADC 12 bits para Volts com ganho e atenuação de ponta de prova (1:1, 10:1, 20:1).

### Fase 4: Protocolo USB, Decodificação e Mock Transport (Concluída)
- [x] Implementação type-safe de construtores de pacotes em `include/hantek/protocol/packets.hpp`.
- [x] Lógica de arredondamento de canais físicos ímpares e descarte de dummy lanes no hardware.
- [x] Desentrelaçamento de dados nos modos Triggered e Roll.
- [x] Interface `ITransport` e implementação `MockTransport` para testes sem hardware físico.
- [x] Implementação de `UsbTransport` e `UsbDevice` integrados com `libusb-1.0`.
- [x] Suíte de testes de protocolo e handshake (`tests/test_protocol.cpp` e `tests/test_usb_device.cpp`).

### Fase 5: Ferramenta de Linha de Comando Polimórfica (CLI) (Concluída)
- [x] Implementação de `tools/hantek_cli.cpp` com suporte a `--mode sim`, `--mode replay` e `--mode usb`.
- [x] Renderização de sparklines ASCII ao vivo no terminal para visualização imediata da forma de onda.
- [x] Tabela de métricas elétricas em tempo real.
- [x] Exportação de capturas multicanal para arquivos CSV (`--export-csv`).
- [x] Executável compilado estaticamente e testado em todos os modos.

### Fase 6: Diagnóstico Automotivo Especializado (Próxima Etapa)
- [ ] Catalogação dos 86 presets automotivos em estrutura C++23 reutilizável.
- [ ] Analisador de primário e secundário de ignição (kV de disparo, tempo de queima/dwell).
- [ ] Serializador e gravador de arquivos `.amr`.

### Fase 7: Interface Gráfica Moderna (Qt 6 / QML / C++23) (Planejada)
- [ ] Gráfico osciloscópico de alta taxa de quadros (60+ FPS) com aceleração gráfica.
- [ ] Painel lateral automotivo com seleção direta de veículos/sistemas.
- [ ] Controles de gerador de funções e testes de atuadores.
