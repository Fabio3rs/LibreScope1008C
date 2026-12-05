# C++23 Reconstruction Roadmap for Linux
## Projeto Hantek 1008C Native Linux Re-architecture

### 1. Architecture View

The Linux implementation aims at modernity, high performance, low coupling and strict compliance with the standard **C++23**.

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

### 2. Incremental Implementation Phases

#### Phase 1: Data Foundation and Validator AMR (Completed - 100%)
- [x] Reverse engineering of the `.amr` format structure (`HTK-DSO-AM` and `HTK-NEW-AM`).
- [x] Robust parser implementation in C++23 with `std::span` and `std::expected` (`include/hantek/core/amr_parser.hpp`).
- [x] Implementation of the serialiser and bidirectional recorder `AmrWriter` (`include/hantek/core/amr_writer.hpp`).
- [x] Bit-to-bit validation in all 87 files from the original automotive library.
- [x] Automated unit testing suite with 12 test cases (`tests/test_amr_parser.cpp`).

#### Phase 2: Backend of Simulation and Reproduction of Captures (Completed - 100%)
- [x] Implementation of `SimulatedDevice` (`include/hantek/backends/simulated_device.hpp` and `src/backends/simulated_device.cpp`).
- [x] Double support: synthetic multichannel mathematical generator (senoid, square, triangular, saw tooth, pulse, noise) and replay in capture streaming `.amr`.
- [x] Modern competition C++23 with `std::jthread`, `std::stop_token` and zero-deadlock atopics.
- [x] Unit simulation test suite (`tests/test_simulated_device.cpp`).

#### 3 Phase: Digital Signal Processing Layer (DSP) and Measurements (Completed - 100%)
- [x] Analog metric structure `ChannelStatistics` in `include/hantek/core/samples.hpp`.
- [x] Vectorized calculation of Vmin, Vmax, Vpp, Vmedium and Vrms per channel.
- [x] Frequency estimation algorithm by edge detection with hysteresis.
- [x] Advanced signal processor `SignalProcessor` (`include/hantek/dsp/measurements.hpp`):
  - [x] Working cycle measurement (Duty Cycle) and pulse width (Pulse Width in $\mu$s).
  - [x] Software shooting detection (`detect_trigger_edge`) with sub-sample interpolation.
  - [x] Decimation algorithms by mean block and linear interpolation for graphical rendering.
- [x] Unit testing suite of DSP (`tests/test_dsp.cpp`).

#### 4 Phase: USB Protocol, Decoding and Mock Transport (Completed - 100%)
- [x] Type-safe implementation of package builders in `include/hantek/protocol/packets.hpp`.
- [x] Strict rounding logic of unique physical channels and discard of dummy lanes in hardware.
- [x] Data deinterlacing in Triggered and Roll modes.
- [x] `ITransport` interface and `MockTransport` implementation for physical hardware-free testing.
- [x] Implementation of `UsbTransport` and `UsbDevice` integrated with `libusb-1.0`.
- [x] `usb_compat.cpp` compatibility Shim for robust static linking in MinGW/UCRT. environments
- [x] Protocol and handshake test suite (`tests/test_protocol.cpp` and `tests/test_usb_device.cpp`).

#### 5 Phase: Polymorphic Command Line Tool (CLI) (Completed - 100%)
- [x] Implementation of `tools/hantek_cli.cpp` with support for `--mode sim`, `--mode replay` and `--mode usb`.
- [x] ASCII live-sparklines rendering at the terminal for immediate waveform viewing.
- [x] Table of real-time electrical metrics.
- [x] Export of multichannel captures to CSV (`--export-csv`) files.
- [x] Executable compiled statically and tested in all modes.

#### Phase 6: Specialized Automotive Diagnosis (Completed - 100%)
- [x] Catalogization and structuring of automotive knowledge base (`include/hantek/automotive/preset_database.hpp`).
- [x] 13+ mapping automotive diagnostics essential for the actual library `.amr` files.
- [x] Category consultation methods (Ignition, Injection, Sensors, CAN Dam, Actuators) and by unique identifier.
- [x] Automatic loading and validation of reference waveforms (`load_reference_waveform`).
- [x] Unit testing suite of automotive presets (`tests/test_automotive_presets.cpp`).

#### Phase 7: GoogleTest Suite and Modern Build System CMake (Completed - 100%)
- [x] Full integration of the GoogleTest library (`vendor/googletest/`) with comprehensive suite (`tests/gtest_main.cpp`).
- [x] Modern `CMakeLists.txt` creation with CTest, static libraries (`hantek_core`, `hantek_usb`), compilation targets and static flags.
- [x] Successful 100% execution on 7 test targets via CTest (`ctest --test-dir build`).
- [x] Successful execution of 100% in the automated Python orchestrator (`python tests/run_all_tests.py`).

#### Phase 8: Modern Graphic Interface (Qt 6 / QML / C++23) (Completed - 100%)
- [x] High frame rate oscilloscopy chart (60+ FPS) with graphical acceleration Scene Graph (OpenGL ES / Vulkan).
- [x] Custom `WaveformSceneGraphItem` item with Min/Max decimation on CPU and reusable geometry nodes (`ensure_geometry`).
- [x] Function selection panel and automotive diagnostic tree integrated to the tree QML.
- [x] Overlay view of 8 virtual function generator and waveforms programmable tracks (`generator_scenegraph_item.cpp`).
- [x] Peaceful coexistence with the legacy frontend Qt Widgets (`hantek_gui`), both compiling and operating.

#### Phase 9: Headless Acquisition and Streaming Datalogger (.lsrec) (Completed - 100%)
- [x] Specification and implementation of binary format streaming append-only with 64 bytes header (`LSREC01\0`) and 36 bytes blocks with sync marker `0xAA55BEEF`.
- [x] Full validation of CRC32 `constexpr` per sample block.
- [x] Real-time telemetry thread-safe `SessionTelemetry` (blocks, samples, throughput MB/s, kSa/s, gaps, overruns).
- [x] Resilient reader with dynamic synchronism and recovery against abrupt shutdowns or file end corruption.
- [x] Headless daemon utility `librescope_acqd` with post-session check (`--verify`).

#### Phase 10: Consolidation of Protocol USB and DSP (Completed - 100%)
- [x] Reverse engineering of the Roll (`0xC7`/`0xC8`) and Scan commands (`0xC9`/`0xCA`) from `HTNTLVDll.dll`.
- [x] Telemetry decoding of the microcontroller internal temperature sensor.
- [x] FFT scale normalization: $20 \log_{10}(V_{\text{peak}})$ support of the original software and standard dBV RMS ($1\,\text{V}_{\text{RMS}} = 0\,\text{dBV}$, $-3.01\,\text{dB}$ for peak 1 V).
- [x] Validation of secondary ignition algorithm with decoding and calibration of scale $V_{\text{div}}$.

#### 11 Phase: CI Multiplatform and Uncoupled Tests (Completed - 100%)
- [x] Decoupling of proprietary file dependencies in the test suite (round-trip synthetic fixtures).
- [x] Linux support (GCC 14 / Ubuntu 24.04) and Windows (MinGW64 Qt 6.7) in workflow GitHub Actions.
- [x] 11/11 automated test suites approved in CTest.
