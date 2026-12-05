# Presentation Layer Models

This document describes the bridge between the C++23 instrumentation logic and the Qt Quick/QML declarative ecosystem, centered on the `OscilloscopeController` and `GeneratorController` controllers.

---

## 1. Responsibilities Separation Principle

To ensure maximum performance and prevent runtime JavaScript/V4 do QML perform heavy numerical operations:
- **QML** acts purely as a visual layout orchestrator, bindings of high-level properties, control of dialogue flows and reactions to user events (click, drag, zoom wheel).
- O **C++23** stores acquisition buffers, performs the calculation of scalar measurements ($V_{\text{pp}}$, $V_{\text{max}}$, $V_{\text{min}}$, $V_{\text{mean}}$, $V_{\text{rms}}$, Frequency), performs secondary ignition analysis and generates thread-safe copies for the graphical renderer.

---

## 2. `OscilloscopeController`

Located in `include/hantek/presentation/oscilloscope_controller.hpp` and implemented in `src/presentation/oscilloscope_controller.cpp`.

### Properties Exposed to QML (`Q_PROPERTY`):
- `running` (`bool`): Indicates whether the acquisition pipeline is active.
- `mode` (`int`): Operation mode (0 = Synthetic, 1 = Replay AMR, 2 = Hardware USB Real).
- `timebaseIndex` (`int`): Sample rate index selected (500 ns/div to 500 µs/div).
- `timebaseText` (`QString`): Readable text of the current sampling rate (e.g. `"200 kSa/s"`).
- `triggerChannel` (`int`): Selected firing channel (0 to 7).
- `triggerLevel` (`double`): Volts firing voltage.
- `triggerSlope` (`int`): Ascent edge (0) or descent (1).
- `diagnosticText` (`QString`): Real-time automotive diagnostic line (`FIRE`, `BURN VOLT`, `BURN TIME`).
- `currentPresetName` (`QString`): Active automotive preset name.
- `currentAmrFile` (`QString`): Name of the downloaded capture file.

### High Performance Methods (`Q_INVOKABLE`):
- `void start()`, `void stop()`, `void single()`: Instrument flow control.
- `bool loadAmrFile(const QString& filePath)`: Parser of the format AMR owner Hantek with loop playback.
- `bool applyPreset(const QString& presetId)`: Application of original automotive database presets.
- `bool exportCsv(const QString& filePath)`: Tabular export of captured samples.
- `QString getMeasurement(int channel, const QString& param)`: C++ precalculated telemetry instant reading.
- `std::vector<float> get_channel_data_copy(size_t ch)`: Thread-safe extraction with `std::mutex` block consumed exclusively by `WaveformSceneGraphItem`.

---

## 3. `GeneratorController`

Located in `include/hantek/presentation/generator_controller.hpp` and implemented in `src/presentation/generator_controller.cpp`.

### Recursos Implementados:
- **8 Independent Logic Trails:**Generated in the standard angular domain from $0^\circ$ to $720^\circ$ (four-stroke engine cycle).
- **CKP 60-2:**Exact simulation of indutivo/hall crankshaft sensor with 58 active teeth and 2 teeth gap for reference of PMS (Higher Dead Point).
- **Synchronism with CMP Command:**Low valve control pulse on the D2 track correlated with the rotation of the crankshaft on the D1 track.
- **$T_1$ e $T_2$:**Interactively adjustable by mouse or QML properties with automatic read banner:
  $$\Delta T = |T_2 - T_1|, \quad \text{Ângulo do Ciclo} = \frac{\Delta T}{T_{\text{ciclo}}} \times 720^\circ$$
- **Fine fit:** Frequency from 10 Hz to 100 kHz and Duty Cycle from 1% to 99%.
