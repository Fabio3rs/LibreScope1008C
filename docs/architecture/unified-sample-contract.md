# Unified Contract for Samples, Units, Time, and Validity (G09)
## LibreScope1008C — C++23 Data Architecture

This document formally defines the common data contract that governs all layers of LibreScope1008C: physical USB intake, simulated backend, importers and exporters of legacy files (AMR, RFC, CSV), high integrity session recorder and reader (LSREC v1/v2), reference channels and mathematical channels (FFT, algebraic operations).

---

## 1. Fundamental Principles

1. **Strict Separation between Physical Data and Visual Presentation:**
   - The analog data measured on each channel represents a real physical magnitude at the measurement point (e.g. Volts Voltage, Amperes Current, °C Temperature).
   - Zoom adjustments in the grid (segundos/divisão, volts/divisão), horizontal translation (pan) and vertical displacement in the graphical interface are strictly rendering properties and **never** alter the sample vectors, automatic statistics, calculations of FFT or automotive diagnostics.
2. **Preservation of Gross Data and Traceability:**
   - The batch of samples (`SampleBatch`) preserves both the raw words of the A/D converter of 12 bits (`RawSample`, 0..4095) and the samples converted into physical quantities (`VoltageSample`, float).
   - The conversion is governed by the `ChannelTransform` structure, which documents zero point (`cal_zero`), EEPROM calibration gain (`cal_gain`), nominal hardware resolution (`v_per_lsb`) and attenuation of the test tip or transducer (`probe_attenuation`).
3. **Temporal Quality and Measurement Invalidity:**
   - Every batch of data carries its temporal provenance (`TimeQuality`).
   - When the sampling rate is unknown (`TimeQuality::Unknown`), absent or not finite, any calculation that depends on exact time base (such as frequency estimate, period, duty cycle and climbing time) is invalidated (`freq_valid = false`, `estimated_freq_hz = 0.0f`).
4. **Honest Discontinuity Treatment (Gaps):**
   - USB package losses, queue overloads of the recorder or temporal interruptions are explicitly signaled through `has_discontinuity = true` and `gap_duration_ns`.
   - **Invented Sample Prohibition:** It is strictly prohibited to fill sampling gaps with false zeros or artificial linear interpolations at acquisition and recording level.

---

## 2. Sample Lot Structure (`core::SampleBatch`)

The `include/hantek/core/samples.hpp` definition unifies the following fields:

```cpp
struct SampleBatch {
    // 1. Identidade e Proveniência
    uint64_t sequence_id{0};                      // Número sequencial contínuo e monotônico do bloco
    std::string session_id{""};                   // Identificador único da sessão de aquisição
    SignalSource source{SignalSource::UsbHardware};// Origem do sinal (USB, Simulado, Replay, etc.)
    uint32_t configuration_segment_id{0};         // ID do segmento homogêneo de configuração

    // 2. Temporização e Rastreabilidade
    double timestamp_seconds{0.0};                // Timestamp relativo do início do lote em segundos
    double sample_rate_hz{0.0};                   // Taxa de amostragem efetiva de cada canal
    TimeQuality time_quality{TimeQuality::HardwareClock}; // Qualidade do relógio (Hardware, Monotônico, etc.)
    uint64_t utc_anchor_ns{0};                    // Âncora absoluta UTC (nanossegundos desde Unix Epoch)
    std::optional<uint64_t> host_timestamp_ns{};  // Timestamp monotônico do host (steady_clock) ao processar
    std::optional<uint64_t> host_arrival_ns{};    // Instante de recepção do pacote USB pelo host

    // 3. Trigger e Desvio Intercanal (Skew)
    std::optional<size_t> trigger_sample_index{}; // Índice da amostra em que o evento de trigger ocorreu
    std::array<double, 8> channel_skew_ns{};      // Atraso temporal entre canais devido ao mux do ADC

    // 4. Lacunas e Descontinuidades
    bool has_discontinuity{false};                // Sinaliza ocorrência de gap ou perda antes deste lote
    uint64_t gap_duration_ns{0};                  // Duração estimada do intervalo ausente em nanossegundos

    // 5. Dados Físicos, Dados Brutos e Transformações
    std::array<std::vector<VoltageSample>, 8> channels; // Amostras convertidas em grandezas físicas
    std::array<std::vector<RawSample>, 8> raw_channels; // Códigos brutos do ADC de 12 bits (0..4095)
    std::array<ChannelTransform, 8> transforms;         // Regra de transformação para cada canal

    // 6. Varredura Parcial
    std::vector<RawSample> trailing_adc_words;    // Amostras parciais no final da varredura
    uint8_t physical_scan_width{0};               // Largura da varredura física multiplexada
};
```

---

## 3. Signal Origin (`SignalSource`)

| Enum | Description |
|---|---|
| `UsbHardware` | Physical sampling obtained from the USB Handek 1008C oscilloscope in real time. |
| `Simulated` | Internal synthesized generator for hardware-free testing and demonstration. |
| `RecordingReplay` | Reproduction of pre-recorded data (LSREC v1/v2, AMR, CSV). |
| `ReferenceTrace` | Frozen or imported static trace as reference curve (RFC). |
| `MathChannel` | A+B, A-B, FFT, etc. |

---

## 4. Time Quality and Watches (`TimeQuality`)

In the Hantek 1008C, analog sampling is governed by the hardware timer of the STM32 microcontroller. However, the packages move through the USB bus through Bulk transfers, subject to buffering by the driver and operating system:

- **`HardwareClock`:**Exact nominal rate calculated from the USB (`0xA3`) divider code and the amount of physical channels activated (`protocol::triggered_channel_rate_hz` or `protocol::continuous_channel_rate_hz`).
- **`HostMonotonic`:** Range measured by the host clock `std::chrono::steady_clock`. Useful for jitter audit and delivery latency.
- **`InterpolatedOrInferred`:** Rate deducted from external file counters or timestamps without explicit header.
- **`Unknown`:**When the sampling rate is not known or could not be determined. In this state, time and frequency measurements are strictly disabled in UI and statistics.

---

## 5. Channel Trackable Transformation (`ChannelTransform`)

The physical conversion of a gross sample of the ADC $D_{\text{raw}} \in [0, 4095]$ em sua grandeza física $V_{\text{phys}}$ segue:

$$V_{\text{phys}} = (D_{\text{raw}} - \text{cal\_zero}) \times (\text{v\_per\_lsb} \times \text{cal\_gain}) \times \text{probe\_attenuation} + \text{cal\_offset}$$

And the exact reverse operation:

$$D_{\text{raw}} = \text{clamp}\left(\text{cal\_zero} + \frac{V_{\text{phys}} - \text{cal\_offset}}{\text{v\_per\_lsb} \times \text{cal\_gain} \times \text{probe\_attenuation}}, 0, 4095\right)$$

### Supported Physical Units (`PhysicalUnit`)
- **`Volts` (V)**and**`Millivolts` (mV)**: Normal oscilloscope signals with 1X or 10X tips.
- **`Amperes` (A)**and**`Milliamperes` (mA)**: Current measurement with amperimetric claws Hantek CC-65 (10 mV/A or 1 mV/A) or CC-650.
- **`Celsius` (°C)**: Temperature telemetry of the ARM (`0xE4`/`0xE6`).
- **`Hertz` (Hz)**and**`Seconds` (s)**: FFT spectrum and temporal domains.
- **`RawCounts` (counts)**: Direct inspection of A/D converter (debugging and calibration).
