# Feature Inventory of the Original Hantek 1008C Software (v1.0.14)

This document exhaustively describes the functional coverage of the original Windows software, mapping resources, screens, responsible binaries and the status of reconstruction in **C++23**.

---

## 1. Module Mapping and Responsibilities

| Binary Module | Formato / Arquitetura | Primary Functional Responsibility | Evidence and Key Symbols |
| :--- | :--- | :--- | :--- |
| **`Scope.exe`** | PE32 x86 (MSVC 2008 MFC) | Main graphical interface (MDI/SDI), menus, thread orchestration, `.amr` and `.hta` loading, automotive diagnostic drive | MFC classes: `CMainFrame`, `CAutomotive`, `CGraphView`, `CScopeDoc`. RVA `0x00401360` (secondary ignition diagnosis) |
| **`HTNTLVDll.dll`** | PE32 x86 C-export | Hardware abstraction layer (HAL) and native USB protocol from Hantek 1008C | `dsoInitDevice`, `dsoSetCHNum`, `dsoSetCHOpen`, `dsoSetCHVolt`, `dsoSetSampleRate`, `dsoStartCaptureData`, `dsoCaptureFinish`, `dsoReadNormalData`, `dsoReadScanRollData`, `dsoDownload` |
| **`MeasDll.dll`** | PE32 x86 C-export | parametric signal measurement algorithms and automotive ignition diagnostics | `PreMeas`, `CalVpp`, `CalRMS`, `CalFrequency`, `CalPeriod`, `CalRiseTime`, `CalFallTime`, `CalPDutyCycle`, `CalPPulseWidth`, `AMCalSecondaryIgnitionPlugLead` |
| **`HTFFTDll.dll`** | PE32 x86 C-export | FFT spectral processing, windowing and scale conversion | `dsoHTFFT` (radix-2 Cooley–Tukey algorithm with six windows, Rectangular, Hanning, Hamming, Blackman, Triangular, and Flat-top, with linear or dBV scaling) |
| **`HTDisplayDll.dll`**| PE32 x86 C-export | 2D graphical rendering pipeline in GDI/GDI+ for oscilloscope displays | `HTDrawGrid`, `HTDrawGridNew`, `HTDrawWaveInYTNew`, `HTDrawWaveInXY`, `HTDrawCursorLine`, `HTDrawLevel`, `UserRound` |
| **`HTHardDll.dll`** | PE32 x86 C-export | Shared infrastructure inherited from DSO models of 2 channels (2090/5200) | 416 legacy ordinal exports |
| **`HTSoftDll.dll`** | PE32 x86 C-export | Filters and legacy software processing | Basic mathematical operations between channels |
| **`HTETSDll.dll`** | PE32 x86 C-export | Equivalent Time Sampling (Equivalent Time Sampling) | Used in high frequency models (not applicable to ADC 2.4 MSa/s of 1008C) |
| **`HTLANDll.dll`** | PE32 x86 C-export | Network / Ethernet communication support for bench oscilloscopes | Not applicable to Hantek 1008C (device USB bulk) |
| **`CyUSB.dll`** | PE32 x86 C-export | Generic Cypress USB transport driver | Wrapper for the `CyUSB.sys` kernel driver |

---

## 2. Functional Domain Inventory

### 2.1. Oscilloscope and Acquisition
* **Analog channels:** 8 independent channels (CH1 to CH8).
* **Vertical Sensitivity Tracks:**
  - Range 1: $\pm 400\text{ mV}$ ($10\text{ mV/div}$ a $100\text{ mV/div}$)
  - Range 2: $\pm 2.5\text{ V}$ ($200\text{ mV/div}$ a $500\text{ mV/div}$)
  - Range 3: $\pm 20\text{ V}$ ($1\text{ V/div}$ a $5\text{ V/div}$)
  - Supported end-of-the-art attenuators: 1:1, 10:1, 20:1 (common in automotive), 100:1, 1000:1.
* **Timebases (Timebase):**10 discrete rates (2.4 MSa/s shared, 800 kSa/s, 400 kSa/s, 200 kSa/s, 80 kSa/s, 40 kSa/s, 20 kSa/s, 8 kSa/s, 4 kSa/s, 2 kSa/s).
* **Acquisition Modes:**
  - **Normal / Triggered:** Edge shooting (Rising/Falling), hardware buffer filling (Bank 2 and 3) and block loading of 64 bytes (`0xC6`/`0xA6`).
  - **Scan:**Continuous sampling for slow time bases ($\ge 100\text{ ms/div}$), drain via `0xC9`/`0xCA`.
  - **Roll:** Continuous mode displacement logger type for continuous low frequency monitoring, drain via `0xC7`/`0xC8`.
* **Trigger system:**
  - Sources: CH1 to CH8.
  - Types of Edge: Uphill (Rising) or Downhill (Falling).
  - Shooting Level: Adjustable by DAC of 12 bits (`0xAB`).
  - Modos: Auto, Normal, Single.

### 2.2. parametric Measurements and Statistics (`MeasDll.dll`)
* **Voltage Measurements:**
  - Vpp (Pico a pico): $\text{Vpp} = \frac{V_{\text{div}} \times 8.0}{4095.0} \times (V_{\text{max}} - V_{\text{min}})$
  - Vmax, Vmin, Vmean (Middle arithmetic tension), Vrms (Root Mean Square real), Vtop, Vbase, Vmid, Vamp.
* **Time measurements:**
  - Frequency (Hz): Calculated via hysteresis period detection ($\pm 6\text{ LSB}$).
  - Period (s): Range between consecutive edges of the same polarity.
  - Duty Cycle (%) Positive and Negative: Ratio between pulse width and period.
  - Pulse Width ($\mu\text{s}$): High or low level time.
  - Rise Time (Rise Time) and Descent (Fall Time): Transition time between 10% and 90% of amplitude.

### 2.3. Automotive Diagnosis (`Scope.exe` + `MeasDll.dll` + `.amr` Bank)
* **Secondary Ignition:**
  - Algorithm: `AMCalSecondaryIgnitionPlugLead` in `MeasDll.dll:0x10001D00`.
  - Extracted parameters:
    - **Fire Peak kV:**peak voltage for spark ionization in the sail.
    - **Burn Voltage (Burn Voltage):** Average tension during the burning of the electric arc.
    - **Burn Time:** Duration of the electric arc in the combustion chamber in milliseconds.
    - **Dwell Time:** Coil load time.
* **87 Library Reference Wave Formats (`Hantek1008C/Auto/wfm/`):**
  - Ignition: Primary and Secondary (conventional, DIS, individual coil COP).
  - Injection: Multipoint injectors, direct injection Common Rail (CRD).
  - Sensors: Inductive CKP and Hall, Phase Sensor (CMP), Air Flow (MAF), Collector Pressure (MAP), Lambda Probe (O2 Zirconia and Titanium), Butterfly Sensor (TPS), Detonation Sensor (KS), Temperature Sensor (ECT).
  - Actuators: Slow-motion control valve (IAC), canister solenoid, electronic accelerator.
  - Veicular Communication Networks: CAN-Bus Dam (CAN-High, CAN-Low differential), LIN-Bus.
  - Cargo and Departure System: Start voltage drop, alternator ripple with open diodes.

### 2.4. Spectral Analysis FFT (`HTFFTDll.dll`)
* Algorithm: Fourier Radix-2 Quick Transform Cooley-Tukey ($N = 1024, 2048, 4096$).
* Weighting Windows:
  1. Retangular
  2. Hanning
  3. Hamming
  4. Blackman
  5. Bartlett (Triangular)
  6. Flattop
* Scales: Linear (Vrms) or Logarithmic ($20 \log_{10}(V)$ in dBV).

### 2.5. Signal Generator and DDS (`HTNTLVDll.dll`)
* 8 logical outputs TTL/CMOS configurable for simulation of crankshaft sensors, control axis, injection pulses and programmable quadrada/PWM wave generator.
* Options: `0xA1` (upload table DDS), `0xB7`/`0xBB` (outputs), `0xB9` (time in microseconds).

---

## 3. Traceability Matrix and State of Reconstruction C++23

| Recurso Original | Original Binary | Implementation C++23 | Status | Test Coverage |
| :--- | :--- | :--- | :--- | :--- |
| AMR File Reading | `Scope.exe` | `hantek::core::AmrParser` | **Completo (100%)** | 12 unit tests (`test_amr_parser.cpp`) |
| AMR File Writing | `Scope.exe` | `hantek::core::AmrWriter` | **Completo (100%)** | Bit round-trip test |
| Hardware Abstraction | `HTNTLVDll.dll` | `hantek::core::IDevice` | **Completo (100%)** | Polymorphic Mocks and Backends |
| Backend Simulado | Interno | `hantek::backends::SimulatedDevice` | **Completo (100%)** | 4 unit tests (`test_simulated_device.cpp`) |
| Backend USB | `HTNTLVDll.dll` | `hantek::backends::UsbDevice` | **Completo (100%)** | Lifecycle and handshake test |
| Protocol and Deinterlacing | `HTNTLVDll.dll` | `hantek::protocol::PacketBuilder` | **Completo (100%)** | 9 unit tests (`test_protocol.cpp`) |
| Basic Measurements (Vpp, Vrms, Duty) | `MeasDll.dll` | `hantek::dsp::SignalProcessor` | **Completo (100%)** | 4 unit tests (`test_dsp.cpp`) |
| Secondary Ignition Algorithm | `MeasDll.dll` | `hantek::automotive::IgnitionAnalyzer` | **Implemented** | Automotive test suite |
| FFT Processor and Windows | `HTFFTDll.dll` | `hantek::dsp::FftProcessor` | **Implemented** | DSP Test Suite |
| Catalogue Automotive Presets | `Scope.exe` | `hantek::automotive::PresetDatabase`| **Completo (100%)** | 3 unit tests (`test_automotive_presets.cpp`) |
| CLI Diagnosis and Replay | It didn't exist | `tools/hantek_cli.cpp` | **Completo (100%)** | Verified in 3 operating modes |
| Qt 6 Graphic Interface | `Scope.exe` | `ui/MainWindow` e `ui/WaveformView` | **In Construction** | Smoke automated visual tests |
