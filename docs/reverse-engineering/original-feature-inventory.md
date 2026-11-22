# Inventário Funcional do Software Original Hantek 1008C (v1.0.14)

Este documento descreve exaustivamente a abrangência funcional do software original Windows, mapeando recursos, telas, binários responsáveis e o status da reconstrução em **C++23**.

---

## 1. Mapeamento de Módulos e Responsabilidades

| Módulo Binário | Formato / Arquitetura | Responsabilidade Funcional Primária | Evidências e Símbolos Chave |
| :--- | :--- | :--- | :--- |
| **`Scope.exe`** | PE32 x86 (MSVC 2008 MFC) | Interface gráfica principal (MDI/SDI), menus, orquestração de threads, carregamento de `.amr` e `.hta`, acionamento de diagnósticos automotivos | MFC classes: `CMainFrame`, `CAutomotive`, `CGraphView`, `CScopeDoc`. RVA `0x00401360` (diagnóstico secundário de ignição) |
| **`HTNTLVDll.dll`** | PE32 x86 C-export | Camada de abstração de hardware (HAL) e protocolo USB nativo do Hantek 1008C | `dsoInitDevice`, `dsoSetCHNum`, `dsoSetCHOpen`, `dsoSetCHVolt`, `dsoSetSampleRate`, `dsoStartCaptureData`, `dsoCaptureFinish`, `dsoReadNormalData`, `dsoReadScanRollData`, `dsoDownload` |
| **`MeasDll.dll`** | PE32 x86 C-export | Algoritmos de medição paramétrica de sinais e diagnósticos automotivos de ignição | `PreMeas`, `CalVpp`, `CalRMS`, `CalFrequency`, `CalPeriod`, `CalRiseTime`, `CalFallTime`, `CalPDutyCycle`, `CalPPulseWidth`, `AMCalSecondaryIgnitionPlugLead` |
| **`HTFFTDll.dll`** | PE32 x86 C-export | Processamento espectral FFT, janelamento e conversão de escala | `dsoHTFFT` (algoritmo Radix-2 Cooley-Tukey, 6 janelas: Retangular, Hanning, Hamming, Blackman, Triangular, Flattop, escala linear ou dBV) |
| **`HTDisplayDll.dll`**| PE32 x86 C-export | Pipeline de renderização gráfica 2D em GDI/GDI+ para telas de osciloscópio | `HTDrawGrid`, `HTDrawGridNew`, `HTDrawWaveInYTNew`, `HTDrawWaveInXY`, `HTDrawCursorLine`, `HTDrawLevel`, `UserRound` |
| **`HTHardDll.dll`** | PE32 x86 C-export | Infraestrutura compartilhada herdada de modelos DSO de 2 canais (2090/5200) | 416 exports ordinais legados |
| **`HTSoftDll.dll`** | PE32 x86 C-export | Filtros e processamento de software legado | Operações matemáticas básicas entre canais |
| **`HTETSDll.dll`** | PE32 x86 C-export | Amostragem em tempo equivalente (Equivalent Time Sampling) | Utilizado em modelos de alta frequência (não aplicável ao ADC 2.4 MSa/s do 1008C) |
| **`HTLANDll.dll`** | PE32 x86 C-export | Suporte a comunicação de rede / Ethernet para osciloscópios de bancada | Não aplicável ao Hantek 1008C (dispositivo USB bulk) |
| **`CyUSB.dll`** | PE32 x86 C-export | Driver de transporte Cypress USB genérico | Wrapper para o driver de kernel `CyUSB.sys` |

---

## 2. Inventário por Domínio Funcional

### 2.1. Osciloscópio e Aquisição
* **Canais Analógicos:** 8 canais independentes (CH1 a CH8).
* **Faixas de Sensibilidade Vertical:**
  - Range 1: $\pm 400\text{ mV}$ ($10\text{ mV/div}$ a $100\text{ mV/div}$)
  - Range 2: $\pm 2.5\text{ V}$ ($200\text{ mV/div}$ a $500\text{ mV/div}$)
  - Range 3: $\pm 20\text{ V}$ ($1\text{ V/div}$ a $5\text{ V/div}$)
  - Atenuadores de ponta suportados: 1:1, 10:1, 20:1 (comum em automotivo), 100:1, 1000:1.
* **Bases de Tempo (Timebase):** 10 taxas discretas (2.4 MSa/s compartilhado, 800 kSa/s, 400 kSa/s, 200 kSa/s, 80 kSa/s, 40 kSa/s, 20 kSa/s, 8 kSa/s, 4 kSa/s, 2 kSa/s).
* **Modos de Aquisição:**
  - **Normal / Triggered:** Disparo por borda (Rising/Falling), preenchimento de buffer de hardware (Bank 2 e 3) e descarga em blocos de 64 bytes (`0xC6`/`0xA6`).
  - **Scan:** Amostragem contínua para bases de tempo lentas ($\ge 100\text{ ms/div}$), dreno via `0xC9`/`0xCA`.
  - **Roll:** Modo contínuo tipo registrador de deslocamento para monitoramento contínuo em baixa frequência, dreno via `0xC7`/`0xC8`.
* **Sistema de Trigger:**
  - Fontes: CH1 a CH8.
  - Tipos de Borda: Subida (Rising) ou Descida (Falling).
  - Nível de Disparo: Ajustável por DAC de 12 bits (`0xAB`).
  - Modos: Auto, Normal, Single.

### 2.2. Medições Paramétricas e Estatísticas (`MeasDll.dll`)
* **Medições de Tensão:**
  - Vpp (Pico a pico): $\text{Vpp} = \frac{V_{\text{div}} \times 8.0}{4095.0} \times (V_{\text{max}} - V_{\text{min}})$
  - Vmax, Vmin, Vmean (Tensão média aritmética), Vrms (Root Mean Square real), Vtop, Vbase, Vmid, Vamp.
* **Medições Temporais:**
  - Frequência (Hz): Calculada via detecção de período por histerese ($\pm 6\text{ LSB}$).
  - Período (s): Intervalo entre bordas consecutivas de mesma polaridade.
  - Duty Cycle (%) Positivo e Negativo: Razão entre largura de pulso e período.
  - Largura de Pulso ($\mu\text{s}$): Tempo em nível alto ou baixo.
  - Tempo de Subida (Rise Time) e Descida (Fall Time): Tempo de transição entre 10% e 90% da amplitude.

### 2.3. Diagnóstico Automotivo (`Scope.exe` + `MeasDll.dll` + Banco `.amr`)
* **Ignição Secundária (Secondary Ignition):**
  - Algoritmo: `AMCalSecondaryIgnitionPlugLead` em `MeasDll.dll:0x10001D00`.
  - Parâmetros extraídos:
    - **Tensão de Disparo (Fire Peak kV):** Tensão de pico para ionização da centelha na vela.
    - **Tensão de Queima (Burn Voltage):** Tensão média durante a queima do arco elétrico.
    - **Tempo de Queima (Burn Time / Duration):** Duração do arco elétrico na câmara de combustão em milissegundos.
    - **Dwell Time:** Tempo de carga da bobina.
* **Biblioteca de 87 Formatos de Onda de Referência (`Hantek1008C/Auto/wfm/`):**
  - Ignição: Primário e Secundário (convencional, DIS, bobina individual COP).
  - Injeção: Injetores multiponto, injeção direta Common Rail (CRD).
  - Sensores: Sensor de rotação (CKP indutivo e Hall), sensor de fase (CMP), fluxo de ar (MAF), pressão do coletor (MAP), sonda lambda (O2 Zircônia e Titânio), sensor de borboleta (TPS), sensor de detonação (KS), sensor de temperatura (ECT).
  - Atuadores: Válvula de controle de marcha lenta (IAC), solenoide de canister, acelerador eletrônico.
  - Redes de Comunicação Veicular: Barramento CAN-Bus (CAN-High, CAN-Low diferencial), LIN-Bus.
  - Sistema de Carga e Partida: Queda de tensão de partida, ripple do alternador com diodos abertos.

### 2.4. Análise Espectral FFT (`HTFFTDll.dll`)
* Algoritmo: Transformada Rápida de Fourier Radix-2 Cooley-Tukey ($N = 1024, 2048, 4096$).
* Janelas de Ponderação:
  1. Retangular
  2. Hanning
  3. Hamming
  4. Blackman
  5. Bartlett (Triangular)
  6. Flattop
* Escalas: Linear (Vrms) ou Logarítmica ($20 \log_{10}(V)$ em dBV).

### 2.5. Gerador de Sinais e DDS (`HTNTLVDll.dll`)
* 8 saídas lógicas TTL/CMOS configuráveis para simulação de sensores de virabrequim, eixo de comando, pulsos de injeção e gerador de onda quadrada/PWM programável.
* Opcodes: `0xA1` (upload de tabela DDS), `0xB7`/`0xBB` (saídas), `0xB9` (temporização em microssegundos).

---

## 3. Matriz de Rastreabilidade e Estado da Reconstrução C++23

| Recurso Original | Binário Original | Implementação C++23 | Status | Cobertura de Testes |
| :--- | :--- | :--- | :--- | :--- |
| Leitura de Arquivo AMR | `Scope.exe` | `hantek::core::AmrParser` | **Completo (100%)** | 12 testes unitários (`test_amr_parser.cpp`) |
| Escrita de Arquivo AMR | `Scope.exe` | `hantek::core::AmrWriter` | **Completo (100%)** | Teste de round-trip bit a bit |
| Hardware Abstraction | `HTNTLVDll.dll` | `hantek::core::IDevice` | **Completo (100%)** | Mocks e backends polimórficos |
| Backend Simulado | Interno | `hantek::backends::SimulatedDevice` | **Completo (100%)** | 4 testes unitários (`test_simulated_device.cpp`) |
| Backend USB | `HTNTLVDll.dll` | `hantek::backends::UsbDevice` | **Completo (100%)** | Teste de lifecycle e handshake |
| Protocolo e Desentrelaçamento | `HTNTLVDll.dll` | `hantek::protocol::PacketBuilder` | **Completo (100%)** | 9 testes unitários (`test_protocol.cpp`) |
| Medições Básicas (Vpp, Vrms, Duty) | `MeasDll.dll` | `hantek::dsp::SignalProcessor` | **Completo (100%)** | 4 testes unitários (`test_dsp.cpp`) |
| Algoritmo Ignição Secundária | `MeasDll.dll` | `hantek::automotive::IgnitionAnalyzer` | **Implementado** | Suíte de testes automotivos |
| Processador FFT e Janelas | `HTFFTDll.dll` | `hantek::dsp::FftProcessor` | **Implementado** | Suíte de testes de DSP |
| Catálogo Presets Automotivos | `Scope.exe` | `hantek::automotive::PresetDatabase`| **Completo (100%)** | 3 testes unitários (`test_automotive_presets.cpp`) |
| CLI de Diagnóstico e Replay | Não existia | `tools/hantek_cli.cpp` | **Completo (100%)** | Verificado em 3 modos operacionais |
| Interface Gráfica Qt 6 | `Scope.exe` | `ui/MainWindow` e `ui/WaveformView` | **Em Construção** | Smoke tests visuais automatizados |
