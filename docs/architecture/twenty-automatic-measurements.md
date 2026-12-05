# Catalog and Architecture of the Twenty Automatic Oscilloscope Measurements (G20)

## 1. Overview and Requirements

The task **G20** (first milestone task **M4 — complete oscilloscope tools**) delivers mathematical implementation, formal catalog, analytical validation and integration with the graphical interface of the **twenty parametric automatic measurements**Hantek 1008C (originally computed via `MeasDll.dll` and `Scope.exe`).

### 1.1. The 20 Automatic Measures Implemented

| # | Identificador | Measure Name | Domain | Calculation Method and Definition | Standard Unit |
|---|---|---|---|---|---|
| **1** | `vpp` | Voltage Peak to Peak | Voltage | $V_{\text{pp}} = V_{\text{max}} - V_{\text{min}}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **2** | `vmax` | Maximum Pressure | Voltage | $V_{\text{max}} = \max(x_i)$ | $\text{V}, \text{mV}, \text{kV}$ |
| **3** | `vmin` | Minimum Voltage | Voltage | $V_{\text{min}} = \min(x_i)$ | $\text{V}, \text{mV}, \text{kV}$ |
| **4** | `vmean` | Medium Voltage | Voltage | $\mu = \frac{1}{N} \sum_{i=0}^{N-1} x_i$ | $\text{V}, \text{mV}, \text{kV}$ |
| **5** | `vamp` | Pulse Amplitude | Voltage | $V_{\text{amp}} = V_{\text{top}} - V_{\text{base}}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **6** | `vtop` | Top Level | Voltage | Statistical fashion / histogram (100 bins) in the upper half | $\text{V}, \text{mV}, \text{kV}$ |
| **7** | `vbase` | Base Level | Voltage | Statistical fashion / histogram (100 bins) in the lower half | $\text{V}, \text{mV}, \text{kV}$ |
| **8** | `vmid` | Central Level (50%) | Voltage | $V_{\text{mid}} = \frac{V_{\text{top}} + V_{\text{base}}}{2}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **9** | `vrms` | True RMS Global | Voltage | $V_{\text{rms}} = \sqrt{\frac{1}{N} \sum_{i=0}^{N-1} x_i^2}$ | $\text{V}, \text{mV}, \text{kV}$ |
| **10** | `vcrms` | RMS de Ciclo (Cycle RMS) | Voltage | RMS synchronous number of fundamental periods | $\text{V}, \text{mV}, \text{kV}$ |
| **11** | `overshoot` | Sobressinal Positivo | Voltage | $\frac{V_{\text{max}} - V_{\text{top}}}{V_{\text{amp}}} \times 100\%$ | $\%$ |
| **12** | `preshoot` | Pre-oscillation (Preshoot) | Voltage | $\frac{V_{\text{base}} - V_{\text{min}}}{V_{\text{amp}}} \times 100\%$ | $\%$ |
| **13** | `freq` | Basic Frequency | Temporal | $f = \frac{1}{T}$ via interpolação linear dos cruzamentos | $\text{Hz}, \text{kHz}, \text{MHz}$ |
| **14** | `period` | Basic Period | Temporal | $T = \text{mean}(t_{\text{subida}, k+1} - t_{\text{subida}, k})$ | $\text{s}, \text{ms}, \text{μs}, \text{ns}$ |
| **15** | `rise` | Rise Time (Rise Time) | Temporal | Time between 10% and 90% of $V_{\text{amp}}$ | $\text{s}, \text{ms}, \text{μs}, \text{ns}$ |
| **16** | `fall` | Fall Time | Temporal | Time between 90% and 10% of $V_{\text{amp}}$ | $\text{s}, \text{ms}, \text{μs}, \text{ns}$ |
| **17** | `pos_width` | Largura Positiva (+Width) | Temporal | Duration in which the signal remains above $V_{\text{mid}}$ | $\text{s}, \text{ms}, \text{μs}, \text{ns}$ |
| **18** | `neg_width` | Largura Negativa (-Width) | Temporal | Duration in which the signal remains below $V_{\text{mid}}$ | $\text{s}, \text{ms}, \text{μs}, \text{ns}$ |
| **19** | `pos_duty` | +Duty Cycle (Ciclic Reason) | Temporal | $\frac{+\text{Width}}{\text{Período}} \times 100\%$ | $\%$ |
| **20** | `neg_duty` | -Duty Cycle. | Temporal | $\frac{-\text{Width}}{\text{Período}} \times 100\%$ | $\%$ |

---

## 2. Divergence Resolution: Vrms vs Vcrms (Cycle Measure)

In reverse engineering of original binary `MeasDll.dll`, there was an ambiguity in the nomenclature of the original software between *Vrms* and *Cycle Mean / Cycle RMS*:
- **`Vrms` (Full Window RMS):**Integrates all available samples into the screen buffer without phase synchronization. In short buffers containing cycle fractions (e.g. 1.5 cycles), the global RMS has apparent cyclical variation.
- **`Vcrms` (Cycle RMS):**Locates the first climb cross $t_0$ e o último cruzamento de subida $t_m$ correspondente a um ciclo completo. A integração ocorre estritamente no intervalo $[t_0, t_m]$, eliminating the edge distortion and ensuring the value RMS of the periodic signal at steady state.
- **Case without complete cycle:**When there is less than 1 complete cycle identified in the buffer (or purely DC signal), `cycle_rms_valid` is marked as `false`, returning `"---"` in the interface.

---

## 3. Algoritmo de Topo, Base, Overshoot e Preshoot (IEEE 181 / 1057)

For digital waveforms and pulses containing noise or overtones, the simple reading of $V_{\text{max}}$ e $V_It distorts the true amplitude of the pulse. LibreScope
implements the standard modal histogram of 100 compartimentos (bins):
1. The $[V_{\text{min}}, V_{\text{max}}]$ range is discretized in 100 wide bins $\Delta = \frac{V_{\text{pp}}}{100}$.
2. In the upper half (bins 50 to 99), the highest density compartment defines $V_{\text{top}$.
3. In the lower half (bins 0 to 49), the highest density compartment defines $V_{\text{base}$.
4. If the distribution is uniform or univariate (e.g. pure sinoid, triangular wave or DC), the algorithm resorts with elegance to absolute extremes ($V_{\text{top}} = V_{\text{max}}$, $V_{\text{base}} = V_{\text{min}}$).
5. The supersignal (*Overshoot*) is calculated as the percentage of the excursion that exceeds the upper plateau:
   $$\text{Overshoot} = \frac{V_{\text{max}} - V_{\text{top}}}{V_{\text{amp}}} \times 100\%$$
6. The pre-oscillation (*Preshoot*) is calculated as the percentage of the tour that falls below the lower plateau:
   $$\text{Preshoot} = \frac{V_{\text{base}} - V_{\text{min}}}{V_{\text{amp}}} \times 100\%$$

---

## 4. Noise Rejection and Sub-sample Interpolation

- **Dynamic Hysteresis:** Threshold crossings use hysteresis of $5\%$ from peak to peak amplitude ($h = 0.05 \times V_{\text{pp}}$), to reject ADC thermal noise and oscillation near the threshold $V_{\text{mid}}$.
- **Linear Interpolation Sub-sample:** The exact transition moments $t_{10}$, $t_{50}$ e $t_{90}$ are determined by linear interpolation between the two adjacent samples:
  $$t_{\text{cross}} = (i - 1) + \frac{V_{\text{thresh}} - x_{i-1}}{x_i - x_{i-1}}$$
  This gives sub-sample temporal precision to frequency, period, subida/descida times, and pulse widths.

---

## 5. Auto Validation

The `tests/test_twenty_measurements.cpp` (`TestTwentyMeasurements`) suite validates:
1. `test_sine_wave_all_twenty_measurements`: Perfect analytical coherence of 20 measurements in $1000\text{ Hz}$ and $5.0\text{ V}_{\text{pp}}$ sinusoid.
2. `test_square_wave_with_overshoot_and_preshoot`: Exact detection of plateaus $V_{\text{top}}}/V_{\text{base}}}$, $20\%$ de Overshoot e $10\%Preshoot.
3. `test_dc_signal_invalidation`: Strictly invalidating temporal measures and continuous signal coherence DC.
4. `test_duty_cycle_asymmetry`: Asymmetrical cyclic ratio of $25\%$ / $75\%$ and pulse widths of $1\text{ ms}$ / $3\text{ ms}$.
5. `test_rise_and_fall_time_linear_edges`: Controlled linear transitions measuring $80\text{ µs}$ between $10\%$ and $90\%$.
6. `test_saturation_clipping_detection`: ADC saturation signaling when samples reach $0$ or $4095$ counts.
7. `test_oscilloscope_controller_get_measurement_all_twenty`: Formatting 20 strings for presentation in the Qt Quick graphical interface via `controller.getMeasurement(ch, param)`.
