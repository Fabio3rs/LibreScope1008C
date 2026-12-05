# Precision Corrections and Measurement Calculations (G10)
## LibreScope1008C — Differential Comparison and Defect Resolution

This document reports the reverse engineering investigations in the `MeasDll.dll` module, the reproduction of the original calculus defects and the corrections implemented in C++23 to ensure exact, reproducible and invariant measurements under visual interface changes.

---

## 1. Monotonous Series Minimal Detection Defect (`PreMeas`)

### 1.1. Evidence in the Original Binary (`MeasDll.dll: 0x10001240`)
The `PreMeas` export from the `MeasDll.dll` library (SHA-256 `567a087e...`) was dismantled with `objdump -d`:

```assembly
10001278: 66 8b 01          mov    (%ecx),%ax       ; Amostra atual em ax
1000127b: 66 3b 07          cmp    (%edi),%ax       ; Compara com peaks[0]
1000127e: 7e 05             jle    0x10001285       ; Se <= peaks[0], vai para próximo pico
10001280: 66 89 07          mov    %ax,(%edi)       ; peaks[0] = ax
10001283: eb 68             jmp    0x100012ed       ; PULA DIRETO PARA O FIM DA AMOSTRA!
10001285: 66 3b 47 02       cmp    0x2(%edi),%ax    ; Compara com peaks[1]
...
100012ad: 7e 06             jle    0x100012b5       
100012af: 66 89 47 08       mov    %ax,0x8(%edi)    ; peaks[4] = ax
100012b3: eb 38             jmp    0x100012ed       ; PULA DIRETO PARA O FIM DA AMOSTRA!

; Código de vales/mínimos só é alcançado se ax <= peaks[4] (-32767 inicialmente):
100012b5: 66 3b 02          cmp    (%edx),%ax       ; Compara com troughs[0]
...
100012ed: 83 c1 02          add    $0x2,%ecx        ; Avança ponteiro de amostra
100012f0: 4e                dec    %esi
100012f1: 75 85             jne    0x10001278
```

### 1.2. Original Failure Mechanism
1. The `peaks` array is initialized with $-32767$ (`0x8001`) and the `troughs` array with $+32767$ (`0x7FFF`).
2. Every sample $s > \text{peaks}[4]$ meets one of the peak conditions and performs the unconditional jump `jmp 0x100012ed`.
3. Consequently, for any monotonically increasing signal (e.g. ramp from $10$ to $100$ ADC counts), **all samples enter the peak branches and valley evaluation is completely ignored**.
4. The value returned to `min_trough()` remains frozen in the sentinel boot value ($+32767$), generating absurd calculations of $V_{\text{min}}$ e $V_{\text{pp}} = \text{peak} - \text{trough} < 0$.
5. Similarly, in small series ($< 5$ samples) and constants, the remaining positions contained untreated sentinels.

### 1.3. Correction Implemented in `SignalProcessor::pre_meas`
- The evaluation of peaks and the evaluation of valleys were **completely uncoupled**: each sample is evaluated both for the set of 5 higher peaks and for the set of 5 smaller valleys.
- Small series ($N < 5$) receive saturation filling clamping from the actual extremes observed, eliminating spurious sentinel values.
- Tested and validated on `tests/test_measurement_corrections.cpp` with increasing, decreasing ramps, constant series, small series ($N=2$) e saturações ($\pm 4095$).

---

## 2. Decoupled Ignition Analysis in relation to the Presentation V/div

### 2.1. Problema Anterior
In the original software and the initial versions of the backend:
- The analysis of secondary ignition waveforms (`IgnitionAnalyzer::analyze_secondary`) converted the physical stresses back to "equivalent ADC counts" using the visual screen scale (`volt_div`):
  $$\text{adc\_counts} = \frac{V \times 4095.0}{\text{volt\_div} \times 8.0}$$
- If the operator changes the vertical zoom on the interface (e.g. from $1\,\text{V/div}$ to $10\,\text{V/div}$ or $0.5\,\text{V/div}$):
  - The amplitude in counts fell artificially below detection thresholds (e.g. $50$ counts for start of burning).
  - Or artificially saturate in 4095 counts at maximum zoom.
  - Automotive diagnostics changed or failed depending exclusively on the visual zoom of the operator on the screen!

### 2.2. Solution Implemented in C++23
- The main method `IgnitionAnalyzer::analyze_secondary(std::span<const float> voltage_samples, double dt)` now operates **exclusively on real physical quantities (Volts) and physical time ($dt$)**:
  - Firing voltage (`fire_peak_voltage`) measured directly at peak Volts/kV.
  - Burn duration (`burn_time_seconds`) and burning voltage (`burn_voltage`) measured directly in the electric arc line in physical units.
  - Results **100% identical and invariant** for any value of `volt_div` visual configured in the interface ($0.5$ to $5000\,\text{V/div}$).

---

## 3. Immediate Diagnosis Invalidation in Absent Signal

- **Previous behavior:**When the ignition signal ceased (e.g. engine off or unplugged test point), `analyze_secondary` returned `valid = false`, but the controller retained the last diagnostic text that was valid indefinitely on the screen.
- **Corrected Behaviour:** In `OscilloscopeController::analyze_ignition`, if `ign_res.valid == false` or if the analog signal is perdido/zerado, the diagnostic text is immediately cleaned (`diagnostic_text_.clear()`), notifying the interface via `diagnosticTextChanged("")` and preventing the permanence of outdated data.
