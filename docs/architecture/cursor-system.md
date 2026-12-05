# Oscilloscope Cursor System Architecture and Implementation (G24)

## 1. Overview and Requirements

The task **G24** delivers the full subsystem of **LibreScope1008C Measurement Courses**, providing strict parity in relation to the original Hantek software (`Scope.exe`) with sub-sampled temporal accuracy and stable operation on touch screens and desktop environments.

The central requirements met include:
1. **Four Cursor Modes Confirmed in Original:**
   - **Vertical (Time):** Two cursors on the temporal axis ($T_1, T_2$). Leituras de $t_1$, $t_2$, $\Delta t = t_2 - t_1$ e frequência equivalente $1/\Delta t = \frac{1}{|\Delta t|}$.
   - **Horizontal (Amplitude):**Two cursors on the level axis ($V_1, V_2$). Leituras de $V_1$, $V_2$ e diferença $\Delta V = V_2 - V_1$ in the physical unit of the source.
   - **Crosshair:** Two-dimensional combination with time and amplitude independent positioning for each cursor ($C_1 = (t_1, V_1)$, $C_2 = (t_2, V_2)$), providing simultaneous readings of time and tension.
   - **Tracking:** The user positions $T_1$ e $T_2$ no tempo; os níveis verticais $V_1$ e $V_2$ automatically follow the waveform of the selected channel in real time through subsample linear interpolation.
2. **Supported Signal Sources:**
   - Any of the 8 analog channels ($CH_1 \dots CH_8$).
   - Series derived from the Mathematical Channel (G22, with magnitudes like Watts, Ohms, etc.).
   - Independent reference traces (REF).
3. **Calculation in the Physical Field of Data:**
   - The cursor coordinates are stored and calculated strictly in **seconds** and **physical magnitudes** (Volts, Ampers, Watts, etc.), never in arbitrary screen pixel coordinates.
   - Changes in visual viewport (horizontal/vertical, temporal pan, window resizing between 800×480 and 4K) strictly preserve the numerical values read and the differences $\Delta t$ and $\Delta V$.
4. **Numerical Protection and Gaps Treatment:**
   - In $\Delta t = 0$, the equivalent frequency $1/\Delta t$ is protected against zero division, returning `"---"` with invalidation indicator without causing locking or floating point exception.
   - When a tracking cursor focuses on a recording gap (`NaN`) or outside the buffer extension, the corresponding reading is marked as `"---"`.
5. **Integration with Touch/Desktop Presentation and Interaction:**
   - Reactive properties QML in `OscilloscopeController`.
   - Support absolute positioning (`setCursor1Position`, `setCursor2Position`) and relative incremental displacement (`moveCursorDelta(cursor, dt, dv)`), enabling drag-and-drop by mouse and touch gestures.

---

## 2. Cursor Mode Modeling and Reading Formatting

The `CursorSystem::update` method computes the full reading status based on the selected mode:

| Mode | Entradas Ativas | Valid Readings | Automatic Formatting |
|---|---|---|---|
| **Off** | Nenhuma | Nenhuma | `"---"` in all fields |
| **Vertical** | $t_1, t_2$ | $t_1, t_2, \Delta t, 1/\Delta t$ | Prefixos SI de tempo ($\text{s}, \text{ms}, \mu\text{s}, \text{ns}$) e frequência ($\text{Hz}, \text{kHz}, \text{MHz}$) |
| **Horizontal** | $V_1, V_2$ | $V_1, V_2, \Delta V$ | Grandezas físicas com unidade da fonte ($\text{V}, \text{mV}, \text{kV}, \text{A}, \text{mA}, \text{W}, \Omega$) |
| **Crosshair** | $t_1, t_2, V_1, V_2$ | All 7 fields | Full temporal and amplitude readings |
| **Tracking** | $t_1, t_2$ (tempo) | Todos os 7 campos ($V_1, V_2$ rastreados) | $V_1 = y(t_1)$, $V_2 = y(t_2)$ with continuous interpolation |

---

## 3. Interpol Continuous Subsample in Tracking Mode

In follow-up mode, the $t$ moment rarely coincides with an entire discrete sample. The `CursorSystem::sample_at_time` method performs linear interpolation with integrity check:

$$\text{pos} = (t - t_{\text{start}}) \cdot f_s$$
$$j = \lfloor \text{pos} \rfloor, \quad \alpha = \text{pos} - j$$

$$\begin{cases}
\text{se } \alpha \le 10^{-6} \text{e } s_j \text{not NaN/inf}: & y(t) = s_j \\ \text{se } \alpha > 10^{-6} \text{ and
} s_j, s_{j+1} \text{are finite}: & y(t) = (1 - \alpha) s_j + \alpha s_{j+1} \\ \text{if out of range or in sample
NaN}: & \text{invalid} \implies \text{"--"} \end{cases}$$

---

## 4. Automatic Test Suite (`test_cursor_system.cpp`)

The suite covers 7 deterministic scenarios:
1. `test_cursor_vertical_mode`: Validation of $t_1$, $t_2$, $\Delta t$ e $1/\Delta t$ with formatting in ms and Hz; conference of which vertical readings return `"---"`.
2. `test_cursor_horizontal_mode`: Validation of $V_1$, $V_2$, $\Delta V$ in Volts; conference of which temporal readings return `"---"`.
3. `test_cursor_crosshair_mode`: Simultaneous cross-coordinate positioning and all delta verification.
4. `test_cursor_tracking_mode_subsample_interpolation`: Analytical sinusoid monitoring from 10 Vpk to 100 Hz at peaks ($\pm 10\,\text{V}$) and fractional subsample point ($45^\circ \implies 7.071\,\text{V}$).
5. `test_cursor_delta_time_zero_protection`: Zero division protection in $\Delta t = 0$, validating that $1/\Delta t$ returns `"---"`.
6. `test_cursor_tracking_gap_and_out_of_bounds`: Safe behavior for cursors before start, in addition to end or in samples corrompidas/gaps (`NaN`).
7. `test_oscilloscope_controller_cursor_integration`: Integration with `OscilloscopeController`, incremental drive (`moveCursorDelta`), signal update and secure deactivation.
