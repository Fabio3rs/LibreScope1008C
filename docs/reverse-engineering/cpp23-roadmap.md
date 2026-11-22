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

### Fase 1: Fundação de Dados e Validador AMR (Concluída nesta etapa)
- [x] Engenharia reversa da estrutura do formato `.amr`.
- [x] Implementação de parser robusto em C++23 com `std::span` e `std::expected`.
- [x] Testes de leitura dos 87 arquivos do banco de dados automotivo original.

### Fase 2: Backend de Simulação e Reprodução de Capturas
- [ ] Implementação de `SimulatedDeviceBackend` para reproduzir arquivos `.amr` e tráfego USB simulado.
- [ ] Permite desenvolver e testar toda a lógica de processamento e visualização sem o hardware conectado.

### Fase 3: Camada de Processamento de Sinal e Medições (DSP)
- [ ] Conversão ADC para tensão com tabela de calibração.
- [ ] Algoritmo de trigger em software (`SoftTrigger`).
- [ ] Medições automáticas (Vpp, RMS, frequência, tempo de subida/descida).
- [ ] Módulo FFT utilizando biblioteca padrão / algoritmos limpos sem dependências pesadas.

### Fase 4: Camada de Comunicação USB Nativa (`libusb-1.0`)
- [ ] Implementação de `LibUsbBackend` para Linux x86_64.
- [ ] Enumeração via VID `0x0783` / PID `0x5725`.
- [ ] Comunicação via endpoints `0x02` (OUT) e `0x81` (IN).
- [ ] Regras de udev e scripts de instalação no sistema.

### Fase 5: Ferramenta de Linha de Comando (CLI)
- [ ] Descoberta de dispositivos, diagnóstico, calibração e exportação em CSV/JSON.

### Fase 6: Diagnóstico Automotivo Especializado
- [ ] Mapeamento dos presets de sensores/atuadores.
- [ ] Analisador de primário/secundário de ignição (kV de centelha, tempo de queima, Dwell).
- [ ] Comparador de formas de onda em tempo real contra as curvas de referência.

### Fase 7: Interface Gráfica Moderna (Qt 6 / QML / C++23)
- [ ] Gráfico osciloscópico de alta taxa de quadros (60+ FPS) com aceleração gráfica.
- [ ] Painel lateral automotivo com seleção direta de veículos/sistemas.
- [ ] Controles de gerador de funções e testes de atuadores.
