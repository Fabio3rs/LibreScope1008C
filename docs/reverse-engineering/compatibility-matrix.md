# Matriz de Compatibilidade e Comparativo de Funcionalidades
## Hantek 1008C: Software Original vs. Libsigrok vs. Reconstrução C++23

Este documento apresenta a matriz comparativa e rastreabilidade técnica entre:
1. **Software Original Hantek Windows v1.0.14** (`Scope.exe` + DLLs proprietárias Win32)
2. **Implementação Aberta Upstream (`libsigrok` / PulseView)** (Driver comunitário)
3. **Reconstrução Moderna Linux em C++23** (Nossa implementação modular *clean-room*)

---

## 1. Matriz de Recursos e Funcionalidades

| Recurso / Funcionalidade | Software Original Hantek (Win32) | Upstream Libsigrok / PulseView | Reconstrução C++23 (Este Projeto) | Notas Técnicas e Evidências |
| :--- | :--- | :--- | :--- | :--- |
| **Padrão de Linguagem / Compilador** | C/C++ legado (MSVC 2008 / MFC), 32-bit | C99 (GCC/Clang), GLib 2.0 | **C++23 Moderno** (`-std=c++23`), GCC 16+ / Clang 23+ | `std::span`, `std::expected`, `std::jthread`, `std::chrono` |
| **Sistemas Operacionais Suportados** | Windows XP / 7 / 8 / 10 (32/64-bit) | Linux, Windows, macOS, BSD | **Linux Nativo**, POSIX, Windows | Desenvolvido prioritariamente para Linux; compatível com MinGW/UCRT |
| **Driver de Comunicação USB** | `CyUSB.sys` / `CyUSB.dll` / Win32 API (`SetupDi`, `CreateFile`) | `libusb-1.0` assíncrono | **`libusb-1.0` Moderno** com wrapper C++ RAII | Injeção de dependência via interface abstrata `ITransport` |
| **Isolamento e Testabilidade (Mock)** | Não (acoplado a hardware e driver Win32) | Mock emulado básico | **Completo**: `MockTransport` e `SimulatedDevice` | Permite testes unitários 100% determinísticos sem hardware físico |
| **Aquisição Normal / Triggered (`0xA4 0x01`)** | Suportado (drena bancos 2 e 3 via `0xC6`/`0xA6`) | Suportado (modo padrão de captura) | **Suportado**: Encoders, decoders e deinterleaving | Deinterleaving tipo 12-bit Little-Endian verificado |
| **Aquisição Roll Contínuo (`0xA4 0x02` + `0xC7`/`0xC8`)** | Suportado (ring buffer de baixa frequência) | Parcial / instável em taxas baixas | **Suportado**: Encoders e deinterleaver de Roll | Tratamento de palavras auxiliares e descarte de overhead |
| **Aquisição Scan (`0xC9`/`0xCA`)** | Suportado no software Windows | Não implementado | **Especificado e codificado na camada de protocolo** | Opcodes `0xC9` e `0xCA` mapeados diretamente do `HTNTLVDll.dll` |
| **Tratamento de Canais Ímpares ("Dummy Lanes")** | Sim (arredondamento 3->4, 5->6, 7->8 via `0xA0`/`0xAA`) | Sim (arredonda canais ímpares no backend) | **Sim**: Regra rigorosa e decodificador com descarte | Validado via testes unitários em `ProtocolTest` |
| **Trigger de Hardware (Nível via DAC `0xAB`)** | Suportado (resolução 12 bits) | Parcial (suporta configuração básica) | **Suportado**: Tipo-seguro via `PacketBuilder::set_trigger_level` | Mapeado do opcode `0xAB` (`HTNTLVDll.dll:0x10007A60`) |
| **Trigger de Software (Edge / Threshold)** | Suportado no GUI | Implementado via software no PulseView | **Suportado nativamente no pipeline DSP** | `SignalProcessor::detect_trigger_edge` com sub-amostra |
| **Auto-Zero e GND (`0xF5`/`0xF6`)** | Suportado (calibração de offset) | Não implementado (assume offset fixo) | **Suportado**: Comandos `0xF5` e `0xF6` mapeados | Comuta relés analógicos para GND interno |
| **Leitura de Calibração EEPROM (`0xB5`/`0xB6`, `0xF7`..`0xFA`)| Suportado (lê bancos de ganho e offset de fábrica)| Não implementado (usa coeficientes genéricos)| **Suportado no modelo de protocolo** | Recupera tabelas de calibração armazenadas na EEPROM |
| **Watchdog Keepalive (`0xF3`/`0xF4`)** | Thread em segundo plano enviando a cada 250 ms | Não implementado | **Suportado**: `PacketBuilder::keepalive_ping` | Impede timeout e reset do microcontrolador ARM Cypress |
| **Gerador DDS / Sinais Arbitrários (`0xA1`, `0xB7`, `0xB9`)** | Suportado (8 saídas lógicas, simulação de sensores) | Não implementado | **Comandos e protocolo de download codificados** | Mapeamento completo dos opcodes `0xA1`, `0xB7`, `0xB9`, `0xBB` |
| **Leitura de Formato AMR (`HTK-DSO-AM`)** | Suportado (leitura nativa de formas de onda) | Não suportado | **Suportado**: Parser zero-copy com validação | Lê float32 e metadados de calibração por canal |
| **Leitura de Formato AMR Legado (`HTK-NEW-AM`)** | Suportado (leituras antigas de ADC bruto) | Não suportado | **Suportado**: Converte raw ADC 12-bit para tensão | Zero-copy com validação de limites e integridade |
| **Serialização / Escrita de Arquivos AMR** | Sim (ao salvar arquivo no software) | Não suportado | **Suportado**: `AmrWriter` completo (round-trip) | Validado bit a bit com round-trip e checagem de integridade |
| **Replay Temporal de Capturas AMR** | Não (apenas visualização estática) | Não suportado | **Suportado**: `SimulatedDevice(Replay)` | Permite reproduzir arquivos reais como hardware virtual |
| **Catálogo de Presets Automotivos** | Embutido no instalador Windows | Não suportado | **Suportado**: `PresetDatabase` com 13+ diagnósticos | Mapeia sensores, ignição, injetores, CAN-Bus, atuadores |
| **Processamento Digital de Sinais (DSP)** | Básico (Vpp, Vmax, Vmin, Vmean) | Via decoradores PulseView | **Avançado**: `SignalProcessor` integrado | Duty Cycle, Largura de Pulso, Decimação, Interpolação, Estatísticas |
| **Interface de Linha de Comando (CLI)** | Não (apenas aplicativo GUI Win32 MFC) | CLI `sigrok-cli` genérico | **Dedicada**: `hantek_cli` com sparklines e CSV | Suporta modos `--mode sim`, `--mode replay` e `--mode usb` |
| **Integração com Sistema de Build** | Projeto MSVC proprietário | Autotools / CMake complexo | **CMake 3.20+ Moderno** com CTest | Configuração limpa, compilação estática ou dinâmica |
| **Suíte de Testes Automatizados** | Nenhuma suíte de testes pública | Testes pontuais de protocolo | **7 Suítes Automatizadas (100% aprovadas)** | GoogleTest integrado + CTest + Runner Python |
| **Licenciamento e Governança** | Proprietário e fechado (Hantek / CC) | GPL v3+ | **Clean-Room**: Independente, zero código GPL | Reconstrução baseada em especificações de protocolo e binários |

---

## 2. Destaques da Reconstrução C++23

### 2.1. Desacoplamento Arquitetural
Diferente do software original Windows (onde a lógica de interface MFC estava profundamente entrelaçada com as chamadas de driver Win32) e do driver do `libsigrok` (que depende estritamente das estruturas em C do ecossistema sigrok), a nossa arquitetura implementa o princípio da inversão de dependência através de interfaces puras:
* `IDevice`: Interface abstrata de osciloscópio (permite alternar transparentemente entre hardware USB real, simulador matemático sintético e player de arquivos AMR).
* `ITransport`: Interface abstrata de transporte de pacotes (permite alternar entre o backend físico `UsbTransport` com `libusb-1.0` e o backend de testes em memória `MockTransport`).

### 2.2. Robustez e Tratamento de Erros Moderno
* Adoção de `std::expected<T, DeviceError>` para propagação de falhas sem custo de exceções de runtime e sem riscos de travamento.
* Tipagem forte com `enum class` para todos os domínios (faixas de tensão, taxas de amostragem, opcodes de comando, modos de trigger, status do dispositivo).
* Sem ponteiros crus para gerenciamento de vida útil de buffers; uso extensivo de `std::span` e contêineres padrão C++23.

### 2.3. Autonomia de Desenvolvimento e Validação
* A existência do `SimulatedDevice` e do `MockTransport` garante que o desenvolvimento e os testes de regressão de toda a suíte de DSP, formatos de arquivo, diagnósticos automotivos e controle de fluxo funcionem em servidores de CI/CD (inclusive máquinas virtuais Linux sem portas USB físicas conectadas).
