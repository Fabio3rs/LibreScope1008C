# Specialized Automotive Analysis Pipeline (G28)

## 1. Overview
The task **G28** completes the **Marco M5 (Automotive Flow)**delivering a uncoupled and unified pipeline of specialized analysis for the main vehicle subsystems:
1. **Ignition (secondary and primary):**DIS, COP, Distributor, individual coil.
2. **Rotation sensor (CKP):**Fonical wheels 60-2 and 36-1, inductive sensors and Hall.
3. **Phase synchronism (CKP x CMP):** Angular lag in degrees of crankshaft (0..720°) and tolerating teeth.
4. **Fuel Electroinjectors:** Injection time $T_i$, inductive cutting peak (flyback), power voltage and peak current.

All algorithms process **samples in absolute physical units** ($\text{V}$, $\text{kV}$, $\text{A}$, $\text{s}$), without any dependence on the visual display scale ($V/\text{div}$, vertical displacement or pixels on screen).

---

## 2. Diagnostic Models

### 2.1 Ignition (`IgnitionDiagnostic`)
Captures and decomposes the fundamental steps of burning the air-fuel mixture:
- **Fire Tension (`fire_peak_voltage`):**Electric Peak needed to beat the sail gap and ionize the mixture (typical: 8 to 22 kV in secondary, 200 to 400 V in primary).
- ** Burn Line Tension (`burn_voltage`):** Medium tension during the support of the voltaic arch (typical: 1.0 to 2.5 kV).
- ** Burn time (`burn_time_ms`):** Electric arc duration (typical: 1.0 to 2.2 ms).
- ** Dwell time (`dwell_time_ms`):** Magnetic saturation time and coil load.
- **Residue Oscillations (`coil_oscillations`):** Quantity of oscillations LC cushioned after burning, indicating coil winding integrity (expected minimum: 2 to 3 cycles).
- **Polarity (`IgnitionPolarity`):**Automated or forced detection (Positive for direct cylinders, Negative for companion cylinders in DIS systems).
- **Qualitative assessment:** Emission of clear diagnoses (e.g. "short-burning time - poor mix or excessive sailing clearance", "long-burning time - short-wind or rich-mixed", "Flee in coil winding").

### 2.2 Rotation Sensor (`CrankshaftDiagnostic`)
Process the crankshaft sprocket signal:
- ** Sensor Classification (`sensor_type`):** Difference between "Inductive (CA)" (symmetric alternating voltage) and "Hall (Digital)" (soft levels 0V and 5V).
- **Tooth Failure Detection (`missing_tooth_detected`):**Location of the 1 cylinder reference synchronism span in PMS.
- ** Standard Recognition (`detected_pattern`):** Mathematical identification between common patterns:
  - `60-2`: Relationship between failure interval and median period of teeth $\ge 2{,}5$.
  - `36-1`: Relationship between failure interval and median period of teeth $\ge 1{,}75$ and $< 2{,}5$.
  - `Regular`: Unidentified wheel.
- **Rotation Calculation (`engine_rpm`):** Exact estimate of instantaneous rotation in RPM from the frequency of teeth and number of teeth around.

### 2.3 Correlation CKP x CMP (`CkpCmpCorrelation`)
Evaluates mechanical synchronization between the crank tree (CKP) and the valve control tree (CMP):
- ** Angular lag (`phase_offset_deg`):** Angular lag of the phase edge in relation to the failure of the phonic wheel, expressed in degrees of crankshaft in the complete cycle of 4 times ($0^\circ$ to $720^\circ$).
- **Date lag (`tooth_offset`):** Round lag in 6° units, using 60 positions around as a reference even when the CKP identifies a 36-1 wheel.
- **Mechanic Tolerance (`in_tolerance`):** Validation for corrente/correia out-of-point checking or phase-variable clearances (VVT).

### 2.4 Eletroinjetor (`InjectorDiagnostic`)
Analyze the electronic control of the fuel injectors:
- ** Effective Injection Time ($T_i$):** Período em que o transistor da ECU comuta o circuito ao terra ($\text{V} < 3.0\text{V}$).
- **Inductive Cut-off Peak (`flyback_voltage_v`):**Indirect suppressor-suppressor systems with zener-induced magnetic field collapse voltage (typical: 60V to 80V).
- ** Power supply voltage (`supply_voltage_v`):** Base battery line at the start of the cycle.
- **Pico Corrente (`peak_current_a`):** Simultaneous channel sampling with CC-65 current claw.

---

## 3. Robustez and Exceptions Treatment

The pipeline distinguishes measured quantities, interpretation, and conditions that prevent a diagnosis.
- **Insufficient Buffers:** Samples with a count below the minimum event window ($\le 50$ points) result in `valid = false` with explicit motive.
- **Saturation Detection (Clipping):**Preventive signaling when the signal saturates the A/D ($\pm 20\text{V}$) converter limits, instructing the operator to use attenuation or change gain.
- **Noise / Absence of Signal:**Signs with peak to peak amplitude below the cutting threshold ($V_{pp} < 0.2\text{V}$) are categorized as ausentes/inválidos, without false positives.

---

## 4. Equivalence and Parity: Live vs Replay

In accordance with the acceptance criterion of **G28**:
> *Capturing and replaying the same sample produce equivalent results.*

1. **Ao Vivo (Simulator / Hardware):** `AutomotiveAnalyzer` algorithms directly process the batch `latest_batch_` maintained under mutex protection (`data_mutex_`).
2. **Replay (AMR / LSREC profiles):**In the advance of `CaptureReader` blocks or in the loading of `.amr` waveforms, the same batch of quantities is powered, ensuring mathematically identical diagnostics.
3. **Visual Scale:** The change of $V/\text{div}$, vertical position or time base of the interface does not recalculate or distort the physical parameters extracted.

---

## 5. Integration with Presentation (`OscilloscopeController`)

The controller exposes `Q_INVOKABLE` methods that return structured structures `QVariantMap` to the graphical interface and re-update the `diagnosticText` property:

```cpp
Q_INVOKABLE QVariantMap runIgnitionAnalysis(int channel = 0, int polarity = 0);
Q_INVOKABLE QVariantMap runCrankshaftAnalysis(int channel = 0);
Q_INVOKABLE QVariantMap runCkpCmpCorrelation(int ckp_channel = 0, int cmp_channel = 1);
Q_INVOKABLE QVariantMap runInjectorAnalysis(int channel = 0, int current_channel = -1);
```

When an automated diagnostic procedure is selected via `applyProcedure()`, the pertinent analysis is triggered automatically upon the arrival of new data or on the advancement of the replay, updating the reading of the vehicular diagnosis in real time.

---

## 6. Automated Test Coverage

The valid `test_automotive_analyzer` suite:
- Secondary ignition synth with positive and negative polarities (DIS).
- `.amr` real waveform secondary ignition (`AM_IGNITION_S_SDPL.amr`).
- Synthetic CKP 60-2 inductive and 36-1 Hall with exact measurement of RPM.
- Angular phase correlation CKP x CMP in degrees and teeth count.
- Synth and actual electroinjector signal (`AM_ACTUATORS_IP_IVC.amr`).
- Explicit rejection and report of looping failures, insufficient data and regular wheel without fail.
- End-to-end integration with `OscilloscopeController`.


## Automatic window analysis

The Qt controller performs the automatic diagnostic when receiving the uniform daemon window, when publishing a local block and when browsing between neighbors of a gap in the replay. The procedure identifier defines the analyzer and channel. The combined primary and secondary ignition procedure uses CH2 for secondary analysis. Procedures DIS can fix polarity. The selection of a procedure with preset only activates its diagnosis after the application of the preset returns successful.

Each call analyzes the current block. Integration still needs validation with real automotive signals, correlation between primary and secondary and transactional confirmation of presets in daemon.
