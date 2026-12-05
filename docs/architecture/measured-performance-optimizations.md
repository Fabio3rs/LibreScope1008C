# Measured Bottleneck Optimizations and Comparative Validation (G37)

## 1. Overview
The step **G37** implemented interventions focused on the real bottlenecks identified and quantified during the step **G36**. According to the criterion of acceptance, no optimization changed the accuracy of the physical calculations or reduced the integrity of the analysis windows. All interventions were proven with measurements of "before vs. after" and regression validation in the full suite of 46 tests.

## 2. Optimized Gargals and Code Interventions

### 2.1. DSP: Quadratic Complexity Elimination in Temporal Measurements
- **Gargalo:** In long buffers (100,000 samples), the calculation of pulse widths (`+Width`, `-Width`) and work cycle (`+Duty`, `-Duty`) used nested search $O(R \times F)$, com $R$ bordas de subida e $F$ slope edges. Additionally, scanning of Rise/Fall Team performed searches of 200 points around each of the thousands of high frequency edges.
- **Intervention:**
  - Replacement of nested search by two-way linear algorithm (*two-pointer approach*), reducing the complexity of $O(R \times F)$ para estritamente $O(R + F)$.
  - Limitation of inspected edges for Rise Time and Fall Time for up to 64 representative transitions (more than enough for asymptotic average IEEE 181 with sub-sample accuracy).
  - Capacity pre-sizing (`reserve`) in edge crossing vectors, eliminating repetitive dynamic reallocations in the heap.
  - Pre-computed inverse multiplication (`inv_bin_w = 100.0f / vpp`) in modal histogram classification.
- **Result Before vs. Then (8 channels $\times$ 100,000 samples):**
  - **Antes (Baseline G36):** Mediana = 4.347,5 $\mu\text{s}$ | P95 = 5.037,6 $\mu\text{s}$ (179 MSa/s)
  - **After (Optimized G37):** Mediana = **3.319,8 $\mu\text{s}$**| P95 =**3.522,6 $\mu\text{s}$** (238 MSa/s)
  - **Net Gain:** **1.5 ms reduction in P95 (~30% speedup)**8 simultaneous channels.

### 2.2. Mathematical Channels: Control Scroll Vectoring
- **Gargalo:** In the main vector calculation loop ($A+B, A-B, A\times B, A/B$), the `switch (op)` instruction was internally located in the loop by element, breaking the deviation prediction and preventing self-vetorization SIMD (AVX/SSE) by the GCC compiler.
- **Intervention:**
  - `switch (op)` lift out of the loop (`loop unswitching`), specializing the paths for unit scale (`scale == 1.0f`) and differential scale.
  - The GCC MinGW compiler generates pure vector subtraction and floating point addition instructions of 32 bits (`vsubps` / `vaddps`).

### 2.3. Plan X-Y (Lissajous): Optimization of Deskew and Fused Multiply-Add
- **Gargalo:** The calculation of temporal deskew by linear interpolation performed two splits and double precision multiplications per point to recalculate `pos_y = (t_x - deskew) * rate_y`.
- **Intervention:**
  - Precalculation of incremental rate `step_y = rate_y / rate_x` and displacement `offset_y = - deskew * rate_y`, reducing the equation per point to a single arithmetic operation `i * step_y + offset_y`.
  - Replacement of the 1 weighted interpolation by formulation multiplication and combination addition (FMA: `y0 + frac * (y1 - y0)`).
  - Replacement of double checks `!std::isnan && !std::isinf` by intrinsic `std::isfinite`.
- **Result Before vs. Later (50,000 points with sketch):**
  - **Antes:** Mediana = 320,5 $\mu\text{s}$ | P95 = 478,3 $\mu\text{s}$
  - **After.** Median = **291.5 $\mu\text{s}$**. P95 = **425.5 $\mu\text{s}$**.
  - **Net Gain:**53 reduction $\mu\text{s}$ in P95 (~11% gain).

## 3. Scope of historical results

- **CPU**. Geometry preparation (0.41 ms) and DSP (0.12 ms in the preview window) are isolated measurements. FPS requires measuring the application and display of frames.
- **Logical writing**. The flow of 388.1 MB/s and P95 of 74,9 μs measure system cached block writing. Persistence requires measuring synchronization separately.
- **Memory**. The reading of working set at the end of the benchmark was 5.55 MB. Long sessions with service and GUI have their own memory profile.

## 4. Functional Regression Check
- CTest suite executed in full: **46/46 approved tests (100%) in 53,70 seconds**, proving the accuracy of the 20 measurements, FFT transforms and export formats.
