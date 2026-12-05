# Math Channel Architecture, Physical Units, and Time Alignment (G22)

## 1. Overview and Requirements

The task **G22** delivers the complete subsystem of **Mathematical channels** of the LibreScope1008C, providing physical rigor, temporal coherence and functional equivalence in relation to the tools present in the MATH menu of the Handek proprietary software (`Scope.exe`).

The central requirements met include:
1. **Operadores Fundamentais:**
   - Addition ($A + B$)
   - Subtraction ($A - B$)
   - Multiplication ($A \times B$)
   - Division ($A / B$)
   - Polarity Inversion ($-A$)
   - Operations with constant scaling ($A \pm K$, $A \times K$, $A / K$).
2. **Time alignment and resample:**
   - If the input signals share the same sampling rate and time start, the combination is performed directly sample by sample at high speed ($O(N)$).
   - If the signals have different sampling rates or relative time lag (`time_offset_b`), the B signal is resampled on the continuous temporal grid of the signal A linear interpolation pathway, avoiding naive index pairing that would distort phase and time coherence.
3. **Compatibility and Propagation of Physical Units:**
   - **Addition / Subtraction:** Requires dimensional compatibility. Allows for a combination of equivalent quantities with scheduling of SI prefixes (e.g. $\text{V} + \text{mV} \to \text{V}$, $\text{A} - \text{mA} \to \text{A}$). Physically incompatible operations (e.g. $\text{V} + \text{A}$ or $\text{V} - \text{bar}$) are semantically rejected, marking `MathStatus::IncompatibleUnits` and generating clear error message.
   - **Multiplication:** Propagates coherent derived quantities:
     - $\text{V} \times \text{A} \to \text{W}$ (Watts Instant Power)
     - $\text{V} \times \text{V} \to \text{V}^2$
     - $\text{Grandeza} \times \text{Adimensional} \to \text{Grandeza}$.
   - **Division:**
     - $\text{V} / \text{A} \to \Omega$ (Ohms Resistance/Impedance)
     - $\text{Grandeza} / \text{Grandeza idêntica} \to \text{Adimensional}$ (ganho/atenuação ratio)
     - $\text{Grandeza} / \text{Adimensional} \to \text{Grandeza}$.
4. **Numerical Exceptions Robust Treatment:**
   - Division by zero or denominator close to zero ($|B| < 1\times 10^{-7}$): generates sample `NaN` and signals status `ZeroDivisionWarning` (`division_by_zero_occurred = true`), without flow interruption, interface freezing or floating point burst.
5. **Integration with the 20 Automatic Measures (G20):**
   - The resulting series of the mathematical channel automatically feeds the parametric measurement engine (`SignalProcessor::calculate_all_measurements()`), allowing the extraction of True RMS, Vpp, Average Power, Frequency, Period, Duty Cycle and other parameters in real physical units directly on the derived waveform.
6. **Integration with Qt Quick Interface (`OscilloscopeController`):**
   - Propriedades reativas QML (`mathEnabled`, `mathOperator`, `mathChannelA`, `mathChannelB`, `mathScalarB`, `mathUseScalarB`, `mathUnit`, `mathStatus`, `mathValid`).
   - Invocable methods `getMathSamples()` and `getMathMeasurement(param)`.

---

## 2. Physical Units Algebra and Scaling SI

The `MathProcessor::derive_unit` method evaluates the units of the $A$ e $B$ operands and returns the resulting dimensional unit along with the multiplicative scale factors:

$$\begin{aligned}
\text{scale}_a, \text{scale}_b & \gets \text{converting factors to base unit SI} \\ \text{example: } \text{V} + 500\,\text{mV} &\implies \text{scale}_a =
1.0, \text{scale}_b = 10^{-3} \implies 1.0\,\text{V} + 0.5\,\text{V} = 1.5\,\text{V}{V} \end{aligned}$

| Operador | Operating A | Operando B | Unidade Resultante | Semantics / Physics Rule |
|---|---|---|---|---|
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{Volts}$ (V) | Same dimension |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Millivolts}$ (mV) | $\text{Volts}$ (V) | $10^{-3}$ factor applied to B |
| $+$ / $-$ | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | Same dimension |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | **Incompatible** | Immediate semantic rejection |
| $+$ / $-$ | $\text{Volts}$ (V) | $\text{Bar}$ | **Incompatible** | Immediate semantic rejection |
| $\times$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | $\text{Watts}$ (W) | $P(t) = v(t) \cdot i(t)$ |
| $\times$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{V}^2$ | Voltage square |
| $\times$ | $\text{Grandeza}$ | $\text{Unitless}$ | $\text{Grandeza}$ | Escala proporcional |
| $/$ | $\text{Volts}$ (V) | $\text{Amperes}$ (A) | $\Omega$ (Ohms) | Lei de Ohm: $R(t) = v(t) / i(t)$ |
| $/$ | $\text{Volts}$ (V) | $\text{Volts}$ (V) | $\text{Unitless}$ | Reason / Gain |
| $/$ | $\text{Amperes}$ (A) | $\text{Amperes}$ (A) | $\text{Unitless}$ | Reason / Gain |
| Inv | $\text{Grandeza}$ | $-$ | $\text{Grandeza}$ | Polaridade invertida ($-A$) |

---

## 3. Temporal Alignment and Interpol Resample

When sampling rates for A and B are different ($f_{s,A} \neq f_{s,B}$) ou quando há defasagem temporal $t_{\text{offset},B}$:
1. The reference time line is fixed on channel A grid:
   $$t_k = \frac{k}{f_{s,A}}, \quad k \in [0, N_A - 1]$$
2. The corresponding instant on channel B is calculated:
   $$t_{B,k} = t_k - t_{\text{offset},B}$$
   $$\text{pos}_B = t_{B,k} \cdot f_{s,B}$$
3. If $\text{pos}_B < 0$ or $\text{pos}_B > N_B - 1$, the instant is out of channel B temporal coverage; the resulting sample is marked as `NaN`.
4. Otherwise, linear interpolation between adjacent samples:
   $$j = \lfloor \text{pos}_B \rfloor, \quad \alpha = \text{pos}_B - j$$
   $$v_B(t_k) = (1 - \alpha) \cdot B[j] + \alpha \cdot B[j+1]$$

---

## 4. Automatic Test Suite (`test_math_channels.cpp`)

The suite covers 10 deterministic tests:
1. `test_math_addition_subtraction_same_units`: Sum and subtraction check with same unit (V), giving accuracy of $V_{\text{pp}}}$, $V_{\text{max}}$ e $V_{\text{min}}$.
2. `test_math_prefix_scaling`: Automatic prefix conversion SI (Volts + Millivolts).
3. `test_math_incompatible_units`: Strict rejection of physically absurd operations (V + A, V - bar).
4. `test_math_multiplication_power_watts`: Multiplication of current voltage producing instant and average power in Watts ($\text{W}$).
5. `test_math_division_resistance_ohms`: Current voltage division producing resistance in Ohms ($\Omega$).
6. `test_math_division_by_zero_handling`: Division by null denominator and close to zero generating NaNs without locking and marking `ZeroDivisionWarning`.
7. `test_math_invert_operator`: Polarity inversion ($-A$) preserving signal parameters.
8. `test_math_temporal_resampling_and_alignment`: Time resample between 20 kSa/s and 10 kSa/s signals demonstrating cancellation $A - B = 0$.
9. `test_math_twenty_measurements_on_derived_series`: Complete calculation of the 20 automatic oscilloscope measurements (G20) on the series derived in Watts.
10. `test_oscilloscope_controller_math_integration`: Integration end to end with `OscilloscopeController` and QML bindings.
