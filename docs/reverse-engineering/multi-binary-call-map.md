# Multi-Binary Call Map (Scope.exe -> DLLs -> USB Hardware)

This document documents the execution paths, call conventions and interface contracts between the interface MFC (`Scope.exe`), the mathematical processing modules (`MeasDll.dll`, `HTFFTDll.dll`), rendering (`HTDisplayDll.dll`) and control modules USB (`HTNTLVDll.dll`).

---

## 1. Overview of Multi-Module Architecture

```text
               +-------------------------------------------------------+
               |                       Scope.exe                       |
               | (Interface MFC: CMainFrame, CGraphView, CAutomotive)  |
               +---------------------------+---------------------------+
                                           |
         +--------------------+------------+------------+--------------------+
         |                    |                         |                    |
         v                    v                         v                    v
+-----------------+  +-----------------+       +-----------------+  +-----------------+
|   MeasDll.dll   |  |   HTFFTDll.dll  |       | HTDisplayDll.dll|  |  HTNTLVDll.dll  |
|  (Medições &    |  | (Espectro FFT & |       |  (GDI/GDI+ Wave |  |  (Protocolo &   |
|  Diagnósticos)  |  |   Janelamento)  |       |  & Grid Draw)   |  |   USB HAL)      |
+-----------------+  +-----------------+       +-----------------+  +--------+--------+
                                                                             |
                                                                             v
                                                                    +-----------------+
                                                                    |    Hardware     |
                                                                    |  Hantek 1008C   |
                                                                    |   (VID 0x0783   |
                                                                    |    PID 0x5725)  |
                                                                    +-----------------+
```

---

## 2. Detailed Tracking of Execution Flows

### 2.1. Auto Diagnostic Flow: Secondary Ignition Analysis

* **User action:** Selects automotive menu `Vehicle -> Ignition -> Secondary Ignition (Plug Lead)`.
* **Calling Chair:**
  1. `Scope.exe:CAutomotive::OnMenuSecondaryIgnition` loads the corresponding reference file (`AM_IGNITION_S_PL.amr`) and adjusts the time base for $1\text{ ms/div}$ and 1 channel for $10\text{ kV/div}$ (Athenution 10000:1).
  2. With each acquisition board received, `Scope.exe` invokes the automotive analysis routine in `0x00401360`:
     - Itera by the analog channels 8.
     - Gets the raw sample buffer (`short*`) and sampling rate $dt$.
     - Chama dinamicamente `MeasDll.dll:AMCalSecondaryIgnitionPlugLead(samples, count, dt, &dur, &fire_peak, &burn_time, &burn_volt)`.
  3. `MeasDll.dll` executes the algorithm:
     - Sweep the samples to detect the maximum and minimum peak (supporting positive or inverted polarity of waste-spark coils).
     - Calculates the spark peak voltage (`fire_peak = abs(max - min)`).
     - Jump 50 samples after peak firing to enter the steady firing line.
     - Identifies the final oscillation of the coil to demarcate the end of the burn (`burn_time`).
     - Calculates the arithmetic mean of the burning line (`burn_volt`).
  4. `Scope.exe:0x00401360` converts raw values to physical engineering units:
     $$\text{Fire Peak (kV)} = \frac{\text{fire\_peak} \times V_{\text{div}} \times 8.0}{4095.0}$$
     $$\text{Burn Voltage (V)} = \frac{\text{burn\_volt} \times V_{\text{div}} \times 8.0}{4095.0}$$
     $$\text{Burn Time (ms)} = \text{burn\_time} \times 1000.0$$
  5. Format text for display in the status/overlay graphical bar:
     `CH%d Automitve: FIRE=%s, BURN VOLT=%s, BURN TIME=%s, DUR=%s`

---

### 2.2. Oscilloscope Automatic Measurement Flow

* **User action:** Enables automatic measurements of Vpp, RMS, Frequency and Duty Cycle.
* **Calling Chair:**
  1. `Scope.exe:CGraphView::UpdateMeasurements()`
  2. Chama `MeasDll.dll:PreMeas(top_max, top_min, samples, count)`:
     - Fill out 5 peaks and 5 valleys with hysteresis for rejection of spurious transients.
  3. Chama `MeasDll.dll:CalVpp(top_max, top_min, volt_div, 4095)`:
     - Returns peak amplitude to calibrated peak.
  4. Chama `MeasDll.dll:FindPeriod(&period_info, top_max, top_min, samples, count)`:
     - Calculates the 50% threshold between the trimmed peak and the trimmed valley.
     - Apply $\pm 6\text{ LSB}$ hysteresis.
     - Detects 1st ascent border ($t_0$), borda de descida ($t_1$) e 2ª borda de subida ($t_2$).
  5. If the period was found successfully:
     - Chama `MeasDll.dll:CalFrequency(&period_info, dt)` $\rightarrow$ retorna $1.0 / (t_2 - t_0)$.
     - Chama `MeasDll.dll:CalPDutyCycle(&period_info)` $\rightarrow$ retorna $(t_1 - t_0) / (t_2 - t_0)$.
     - Chama `MeasDll.dll:CalPPulseWidth(&period_info, dt)` $\rightarrow$ retorna $(t_1 - t_0) \times dt$.

---

### 2.3. Spectral Analysis Flow FFT

* **User action:** Activates the math window FFT.
* **Calling Chair:**
  1. `Scope.exe:CMainFrame::OnMathFFT()`
  2. Prepares complex buffer interspersed with real (samples) and imaginary (zero) parts.
  3. Chama `HTFFTDll.dll:dsoHTFFT(complex_in, N, window_type, out_magnitudes, is_db)`:
     - `FUN_100010c0` generates the selected weighting window (Hanning, Hamming, Blackman, etc.).
     - Multiply the window by the input signal.
     - Run the FFT Radix-2 algorithm with Cooley-Tukey butterflies and bit reversal.
     - Calculates Euclidean magnitude: $\sqrt{\text{Re}^2 + \text{Im}^2} / (\sum w \times 0.5)$.
     - Se `is_db == 1`, aplica $20 \log_{10}(\text{mag})$.
  4. Returns $N/2$ spectral bins for display on the logarithmic or linear scale chart.

---

### 2.4. Wave Shape Rendering Flow

* **User action:** Continuous acquisition or window resizing.
* **Calling Chair:**
  1. `Scope.exe:CGraphView::OnDraw(CDC* pDC)`
  2. Set up display rectangle and flame `HTDisplayDll.dll:HTDrawGridNew(...)` to draw the axes and grid of 8 vertical divisions by horizontal 10.
  3. For each active channel:
     - Chama `HTDisplayDll.dll:HTDrawWaveInYTNew(hdc, left, top, right, bottom, color, pen_width, samples, sample_count, display_points, trigger_pos, offset_samples, v_zero_ref, time_zoom, v_zoom)`:
       - Fator horizontal: $dx = (\text{width} / \text{display\_points}) / \text{time\_zoom}$.
       - Fator vertical: $dy = (\text{height} \times 0.0002442002442) / \text{v\_zoom}$ (onde $0.0002442 \approx 1/4095$).
       - Convert each sample to screen coordinates: $Y = (\text{v\_ero\_ref} - \text{sample}) \times dy + \text{top}$.
       - Trace the continuous lines between the samples mapped using `MoveToEx` and `LineTo`.
