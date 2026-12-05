# FFT Analysis Architecture and Integration (G21)

## 1. Overview and Requirements

The Fourier Rapid Transform spectral analysis (**FFT**) of LibreScope1008C offers six windows and scales of peak amplitude and RMS. Differences in normalization, windowing and treatment of null bins in relation to `HTFFTDll.dll` were measured in [corpus diferencial](../reverse-engineering/behavior-corpus.md#3-fft-comparison-with-htfftdll).

The central requirements met include:
1. **Asynchronous Uncoupled Processing:**The calculation of FFT is executed in dedicated background thread (`QtConcurrent::run`), ensuring that transforms up to 4096 points do not block or degrade the frame rate (60 FPS) of the Qt Quick graphical interface.
2. **Window Functions (Windowing):** Dynamic implementation and selection of 6 standardized windows: Rectangular, Hanning (Hann), Hamming, Blackman, Flat-Top and Bartlett (Triangular).
3. **Magnitude Scales:** Support for 3 spectral view formats:
   - **Linear:** Absolute physical magnification in volts ($V_{\text{pk}}$) calibrated in frequency of interest.
   - **Decibels (dB):**Logarithmic scale relative to $1\,\text{V}$ peak ($20 \log_{10}(V_{\text{pk}})$). Magnitudes up to $10^{-12}\,\text{V}$ receive the display value of −120 dB.
   - **Decibels RMS (dBV RMS):**Logarithmic scale referenced to $1\,\text{V}_{\text{rms}}$ ($20 \log_{10}(V_{\text{rms}})$), where $V_{\text{rms}} = V_{\text{pk}}} / \sqrt{2}$ for AC components.
4. **Frequency and Phase Spectrum:** Simultaneous magnitude and angular phase extraction ($-\pi$ to $+\pi$ radians) in each compartment (*frequency bin*), allowing analysis of lag between harmonics.
5. **Arbitrary Region Selection:** Ability to select slices or temporal windows (`start_offset`, `count`) within the capture buffer, allowing you to focus the FFT analysis on specific transient events.
6. **Reactive QML integration:** observable properties (`fftEnabled`, `fftChannel`, `fftWindow`, `fftScale`, `fftSize`, `fftPeakFrequency`, `fftPeakMagnitude`, etc.) and invocable methods `getFftMagnitudes()`, `getFftPhases()`, `getFftFrequencies()`.

---

## 2. Asynchronous Execution Architecture

In the original software `Scope.exe`, FFT was computed on the same rendering thread GDI, causing visible lockings when the size of the FFT exceeded 1024 points or when fast channels were updated.

No LibreScope1008C:
- The new batches of samples arrive through the `OscilloscopeController::update_channel_measurements()`.
- The `trigger_fft_calculation()` method safely extracts (under `data_mutex_`) samples from the selected channel and the current sampling rate.
- The pure function `dsp::FftProcessor::compute()` is shipped to the Qt thread pool via `QtConcurrent::run`.
- When completing the calculation, the result is stored atomically under `fft_mutex_` and the `fftResultUpdated()` signal is dispatched asynchronously to the interface thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
- The QML interface updates the spectrum display only when a new valid result is available without ever suspending the main event loop.

---

## 3. FFT Algorithm and Standardization

The `FftProcessor` processing core employs Cooley-Tukey Radix-2 with Time Decimation (*Decimation In Time - DIT*):
1. **Length adjustment:** If the required size is not a 2 power, it is automatically set to the immediate higher 2 power ($N \in \{256, 512, 1024, 2048, 4096\}$). Absent samples are filled with zeros (*zero-padding*).
2. **Window Application and Normalization Coefficient:**
   Each temporal sample $x[i]$ é multiplicada pelo coeficiente de ponderação $w[i]$:
   $$x_w[i] = x[i] \cdot w[i]$$
   The accumulated energy of the $\sum_{i=0}^{N-1} w[i]$ window is computed to restore unit gain in the central frequency:
   $$\text{norm} = \frac{1}{0.5 \sum_{i=0}^{N-1} w[i]}$$
   For the continuous component (DC, bin 0):
   $$\text{norm}_{\text{DC}} = \frac{1}{\sum_{i=0}^{N-1} w[i]}$$
3. **Bit-Reversal Permutation:**Reorders the input vector according to the inversion of the binary digits of the indices in $O(N)$.
4. **Butterfly Stages:** $\log_2(N)$ combination stages using complex unit roots ($e^{-j \frac{2\pi}{len}}$).
5. **Phase and Magnitude Spectral Extraction:**
   Para $k = 0, \dots, \frac{N}{2}-1$:
   $$\text{Mag}[k] = |X[k]| \cdot \text{norm}$$
   $$\text{Fase}[k] = \text{atan2}(\text{Im}(X[k]), \text{Re}(X[k]))$$
   $$f_k = k \cdot \frac{f_s}{N}$$

---

## 4. Spectral Window Comparative

| Window | Width of the Main Lobula | Lateral Lobula Attenuation | Recommended Application |
|---|---|---|---|
| **Retangular** | Estreita ($2 \times \frac{f_s}{N}$) | Fraca (-13 dB) | Rapid Transitionals, Synchronous Impulses or Senoids |
| **Hanning (Hann)** | Moderada ($4 \times \frac{f_s}{N}$) | Boa (-31 dB) | General use, continuous sinusoidal and harmonic signals |
| **Hamming** | Moderada ($4 \times \frac{f_s}{N}$) | Very good (-42 dB) | Analysis of voice signals and acoustic bands |
| **Blackman** | Larga ($6 \times \frac{f_s}{N}$) | Excelente (-58 dB) | Detection of weak harmonics adjacent to strong signals |
| **Flat-Top** | Muito larga ($10 \times \frac{f_s}{N}$) | Reasonable (-44 dB) | Measurement of amplitude with maximum calibration accuracy |
| **Bartlett** | Moderada ($4 \times \frac{f_s}{N}$) | Average (-26 dB) | Soft triangular decomposition |

---

## 5. Automatic Test Suite (`test_fft_integration.cpp`)

The suite covers 8 deterministic and stress scenarios:
1. `test_fft_sine_peak_frequency_accuracy`: Validation of frequency and magnitude accuracy in calibrated frequency analytical sinusoid.
2. `test_fft_window_spectral_leakage_comparison`: Comparison of out-of-band energy scattering between Rectangular, Hanning and Blackman windows with unsynchronized tone.
3. `test_fft_scales_linear_db_dbrms`: Mathematical coherence check between Linear, dB ($20\log_{10}$) and dBV RMS ($V_{\text{pk}}}/\sqrt{2}$).
4. `test_fft_harmonics_detection_square_wave`: Unique harmonic series detection ($f_0, 3f_0, 5f_0$) com razão de amplitudes decrescente ($1, 1/3, 1/5$) in synthetic square wave.
5. `test_fft_phase_sine_vs_cosine`: Phase quadrature verification ($\Delta\phi \approx 90^\circ$ or $\pi/2$ radians) between sinusoid and cosenoid.
6. `test_fft_region_selection`: Time slicing validation of subintervals (`start_offset`, `count`).
7. `test_fft_insufficient_samples_and_unknown_rate`: Robust and non-blocking treatment for zero sampling rates or buffers smaller than 16 samples.
8. `test_oscilloscope_controller_async_fft_integration`: End-to-end integration test with `OscilloscopeController`, asynchronous execution with `QtConcurrent` and reactive signal delivery via Qt Event Loop.
