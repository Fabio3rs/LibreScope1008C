# Behavior Corpus and Differential Comparison (G05)
## Parametric Validation: Controlled vs Theoretical Input vs Original vs LibreScope1008C

This document establishes the formal corpus of test signals for cross-validation between known analytical quantities, the original Hantek software (via `Scope.exe` and `MeasDll.dll`) and the LibreScope1008C.

---

## 1. Behavioral Corpus Table

| Caso ID | Entrada Controlada | Theoretical Analytical Result | Original Software Result | Result LibreScope1008C | Physical Tolerance | Compatibility and Interpretation Decision |
|---|---|---|---|---|---|---|
| **CORP-DC-01** | Signal DC constant $+2.500\text{ V}$, $N=1000$, $f_s=100\text{ kSa/s}$ | $V_{\text{max}} = 2.50\text{ V}$<br>$V_{\text{min}} = 2.50\text{ V}$<br>$V_{\text{pp}} = 0.00\text{ V}$<br>$V_{\text{rms}} = 2.50\text{ V}$<br>Freq = Indefinida | $V_{\text{max}} = 2.50\text{ V}$<br>$V_{\text{min}} = 2.50\text{ V}$<br>$V_{\text{pp}} = 0.00\text{ V}$<br>Freq: traço ou zero | $V_{\text{max}} = 2.500\text{ V}$<br>$V_{\text{min}} = 2.500\text{ V}$<br>$V_{\text{pp}} = 0.000\text{ V}$<br>$V_{\text{rms}} = 2.500\text{ V}$<br>Freq: 0.0 Hz (inválida) | $\pm 10\text{mV}$ (quantification ADC 12 bits) | Compatible. The original software hides frequency in DC; the LibreScope reports explicit false validity / 0.0 Hz. |
| **CORP-SINE-01** | Senoide pura $1000.0\text{ Hz}$, $2.00\text{ V}_{\text{pp}}$ ($A = 1.0\text{ V}$, offset $0.0\text{ V}$), $f_s=100\text{ kSa/s}$ | $V_{\text{max}} = +1.00\text{ V}$<br>$V_{\text{min}} = -1.00\text{ V}$<br>$V_{\text{pp}} = 2.00\text{ V}$<br>$V_{\text{rms}} = 0.7071\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $V_{\text{max}} = 1.00\text{ V}$<br>$V_{\text{min}} = -1.00\text{ V}$<br>$V_{\text{pp}} = 2.00\text{ V}$<br>$V_{\text{rms}} = 0.71\text{ V}$<br>Freq = $1000\text{ Hz}$ | $V_{\text{max}} = 1.000\text{ V}$<br>$V_{\text{min}} = -1.000\text{ V}$<br>$V_{\text{pp}} = 2.000\text{ V}$<br>$V_{\text{rms}} = 0.7071\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $\pm 0.02\text{ V}$ (amplitude)<br>$\pm 2\text{ Hz}$ (frequência) | Total paridade. FFT pico coincide em $1000\text{ Hz}$. Escala dBV do LibreScope oferece tanto peak dB quanto True RMS dBV (-3.01 dBV). |
| **CORP-RAMP-01** | Linear monotonic branch increasing in $-10.0\text{ V}$ a $+10.0\text{ V}$, $N=1000$ | $V_{\text{min}} = -10.00\text{ V}$<br>$V_{\text{max}} = +10.00\text{ V}$<br>$V_{\text{pp}} = 20.00\text{ V}$<br>$V_{\text{mean}} = 0.00\text{ V}$ | Erro no PreMeas original em rampa monotônica crescente quando não há 5 vales distintos. | $V_{\text{min}} = -10.00\text{ V}$<br>$V_{\text{max}} = +10.00\text{ V}$<br>$V_{\text{pp}} = 20.00\text{ V}$<br>$V_{\text{mean}} = 0.00\text{ V}$ | $\pm 1\text{ mV}$ | Deliberate correction: The LibreScope preserves the absolute real minimum even in monotonic series, without sentinel 32767. |
| **CORP-PULSE-01** | Rectangular pulse train $1000\text{ Hz}$, $0\text{ a }5\text{ V}$, Duty $20.0\%$ and $80.0\%$ | Period: $1.000\text{ ms}$<br>+Width (20%): $0.200\text{ ms}$<br>-Width (20%): $0.800\text{ ms}$<br>Duty: $20.0\%$ / $80.0\%$ | Duty Cycle measurements coincide with 1 sample tolerance ($\pm 1\%$). | Period: $1.000\text{ ms}$<br>+Width: $0.200\text{ ms}$<br>-Width: $0.800\text{ ms}$<br>Duty: $20.0\%$ e $80.0\%$ | $\pm 1\%$ de Duty<br>$\pm 10\text{ µs}$ | Total parity. Time calculation at the 50% threshold between Vmin and Vmax. |
| **CORP-CLIP-01** | Cllipping-saturated skull at $\pm 2.50\text{ V}$ limits | $V_{\text{max}} = +2.50\text{ V}$<br>$V_{\text{min}} = -2.50\text{ V}$<br>$V_{\text{pp}} = 5.00\text{ V}$ | Exibe $V_{\text{max}}$ truncado na saturação de tela. | $V_{\text{max}} = +2.500\text{ V}$<br>$V_{\text{min}} = -2.500\text{ V}$<br>$V_{\text{pp}} = 5.000\text{ V}$<br>Freq = $1000.0\text{ Hz}$ | $\pm 5\text{ mV}$ | Parity maintained. ADC saturation signaled in integrity statistics. |
| **CORP-FEW-01** | Insufficient sample set ($N=3$: $1.0\text{ V}, 3.0\text{ V}, 2.0\text{ V}$) | $V_{\text{max}} = 3.0\text{ V}$, $V_{\text{min}} = 1.0\text{ V}$<br>Período / Freq: Indefinidos | Comportamento indefinido ou crash em rotinas que dividem por zero. | $V_{\text{max}} = 3.0\text{ V}$, $V_{\text{min}} = 1.0\text{ V}$<br>Freq = 0.0 Hz<br>Pulse = nullopt | Exato | Defensive treatment C++23 with `std::optional` prevents NaN, division by zero or exception. |

### Direct observation of MeasDll

The above lines compare LibreScope with the expected behavior of the original. In 25/11/2026 the original was actually executed: `tools/vendor_meas_probe.cpp`, compiled for x86 with GCC 16.2 (`C:\mingw32_msvcrt_posix`), loaded the installed `MeasDll.dll` (SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365`) and called `PreMeas`, `CalMaxVolt`, `CalTopVolt`, `CalVpp`, `CalAverage`, `FindPeriod` and `CalFrequency` with synthetic int16 counts. Escala usada: 1 V/div e divisor 8000, logo 1 contagem = 1 mV. [exit from execution](fixtures/vendor-meas-20261125.jsonl) contains seven synthetic cases. The versioned copy uses LF and has SHA-256 `4fbf9f851568a0337a63aa2afdc443a86cef3dea59f1b4ea737e19faa708004e`. The `cal_average` and `expected_mean` fields are in gross counts.

| Caso | Analytical expected | Observado na MeasDll | LibreScope | Explanation |
| --- | --- | --- | --- | --- |
| Rampa crescente −1000…999 | Min −1,000 V; Vpp 1,999 V | `min5` = 32767 ×5; min +32,767 V; **Vpp −31,768 V** | min −1,000 V (`test_pre_meas_increasing_ramp_minimum_defect_fixed`) | Every sample surpasses `max5[0]` and never reaches the minimum branch. |
| Rampa decrescente 999…−1000 | Min −1,000 V; base −0.996 V | Min −1,000 V; **base +32,767 V**(`min5[1..4]` = 32767) | correto | Only the first sample below all maximums enters `min5[0]`; the other positions remain in the sentinel. |
| Global minimum among the first five samples (−2000, then senoid ±500) | Min −2,000 V; Vpp 2.5 V | **min −0.5 V; Vpp 1.0 V** | min −2,000 V (`test_pre_meas_early_minimum`) | The −2000 sample exceeds the initial −32767 value of `max5` and occupies a maximum position, then is overwritten. Default class not registered before. |
| SENoid with period of 100 samples to 100 kSa/s | 1000.0 Hz | 1000.0 Hz | 1000.0 Hz | Multiple period of 2. |
| Period of 101 samples | 990.10 Hz | **980.39 Hz (−0.98%)** | inside 0.1% (`test_frequency_non_integer_period`) | `FindPeriod` measures a single period and examines one sample every two. |
| Period of 37 samples | 2702.70 Hz | **2631.58 Hz (−2.6%)** | inside 0.1% | Same quantization of two samples. |
| 1 kHz Square, 300/−100 200 kSa/s counts | 1000 Hz; mean 100 | 1000 Hz; mean 100 | correto | No divergence. |

Playback, on Windows with the original application installed:

```bash
C:/mingw32_msvcrt_posix/bin/g++ -std=c++23 -O2 -static -o vendor_meas_probe.exe tools/vendor_meas_probe.cpp
vendor_meas_probe.exe "C:/Program Files (x86)/Hantek1008C/MeasDll.dll"
```

In `389ae187`, the probe recompiled with GCC MinGW x86 and the shared generator ran the seven entries on the DLL installed with the same SHA-256. After normalizing line breaks for LF, the output coincided byte to byte with the JSONL version.

---

## 2. Automated Run

The corresponding suite is integrated into the automated tests of CMake / CTest:
- **Test source:**`tests/test_behavior_corpus.cpp`
- **Signal Generator:** `tests/fixtures/corpus_signals.hpp`
- **Target CTest:** `TestBehaviorCorpus`

The x86 probe and the CTest test share the `tests/fixtures/vendor_measurement_signals.hpp` generator. The test reads the seven observed records and verifies extremes and mean against the reference values. For periodic signals, it uses 0.1% tolerance in relation to the theoretical frequency. The case of isolated minimum at first exposed a frequency threshold failure in the LibreScope. Split the histogram by the mean of the samples keeps the two modes of the sinusoid on different sides in this case. The calculation recovers 1 kHz and preserves the absolute minimum of −2 V.

Play command:
```bash
ctest -R TestBehaviorCorpus --output-on-failure
```

## 3. FFT comparison with HTFFTDll

In Windows x86, compile the CMake `vendor_fft_probe` target and run it with the absolute path of `HTFFTDll.dll`. [Test DLL](binary-inventory.md) corresponds to SHA-256 `C9CA173DBD06B65F73617AF9B6DAF23F7ACA332CB7C854293A7DFF44C7FB8075`. The `dsoHTFFT` input point is in `0x10001350` in the analyzed image. JSONL records the magnitudes of DLL and `FftProcessor` for three signals, six windows and two scales, always with N=1.024. Non-finite values are `null`, with separate counters. A non-zero output code signals execution failure or incomplete result. Numerical differences remain in the data for inspection.

In the MinGW x86 Release execution, the original 36 calls returned 1 and all bins were finite. DLL returned 512 bins, and LibreScope returned 513, including Nyquist. O JSONL local `.work/vendor-fft/differential.jsonl` tem SHA-256 `cdf4985abc2a9859333b8de1990015b91a3e6d48802f2ec510ce0573973c2de3`.

The rebuild of `1acd179` with MinGW x86 Release and the same DLL reproduced the SHA-256 above in `.work/vendor-fft/differential-1acd179.jsonl`. The verifier with direct DFT approved the new execution.

The probe and the verifier accept an optional size `256`, `1024` or `2048`. With the same DLL, the 108 pairs passed through documented tolerances. The results are in `.work/vendor-fft/differential-n*.jsonl`. The new execution of N=1.024 had LibreScope magnitudes identical to the previous ones. In DLL, the largest linear difference was 3,85 × 10−15 V and the largest difference in dB was 0,000218 dB, in a bin close to −199 dB.

The size 512 is also accepted by the two programs. On Windows MinGW x86, the same DLL has passed the 36 pairs of N=512 against DFT direct. The local `.work/vendor-fft/differential-n512.jsonl` output has SHA-256 `0bbaa6fdf66eeca26da6965b6c9298227b2dbf8b06fe7381ad4e634b3d57d779`.

Pass the size followed by `--impulse` to the probe and to the verifier to add a 1 V boost to the N/8. position In N=512, the 48 pairs passed on Windows MinGW x86. In the Bartlett window, the linear bin 1 was 6,834 mV in the DLL and 1,961 mV in the LibreScope, according to the different weights of the two windows. The output `.work/vendor-fft/differential-n512-impulse.jsonl` has SHA-256 `b868e00158f115088403c5a60b29f86af6ff48acd510c9c6b9c2e621f2529419`. The option is independent of the corpus of 36 pairs already published.

| Input and scale | DLL | LibreScope |
| --- | --- | --- |
| Zenoid 1 V peak in bin 64, linear, rectangular windows, Hann, Hamming and Blackman | Peak in bin 64 | Same peak and absolute difference lower than 1 μV in all common 512 bins |
| DC 1 V, retangular, linear | Bin DC de 2 V | Bin DC de 1 V, as per the constant input |
| DC 1 V, retangular, dB | Bin DC de 6,0206 dB | Bin DC de 0 dB |
| 1 SENoid peak in bin 64,5, linear, Bartlett | Peak in bin 64, 0,75634 V | Peak in bin 65, 0,81092 V |

The two cases of DC were checked against the table values with absolute `1e-6` tolerance on the respective scales. Bartlett and Flattop windows also showed differences in the bins adjacent to the peaks. Near the null range, the −120 dB floor of the LibreScope and the treatment of DLL produce large differences, so a single tolerance for all bins in dB would be inadequate.

With DC input from 1 V, the 512 linear bins of the window called Bartlett by the DLL coincide with the magnitude spectrum of a linear ramp. Bin DC is 2 V and the others follow `2 / ((N−1) sin(πk/N))`, with maximum absolute error of 5,9 × 10−15 V in the corpus. This observation does not determine the direction of the ramp, as the output records only magnitudes. The verifier uses this case to identify changes in the DLL signature.

An additional scan sent a unit impulse in each of the 1.024 positions and read the bin DC linear. In the 4 window, the response dropped from 0,00390625 V to zero and coincided with the standard down ramp `4(N−1−i)/(N(N−1))`, with maximum error of 1,4 × 10−18 V. In the 5 window, a second scan added a 2 amplitude boost at the 512 position as a signal reference. The relative weights inferred, with positive signal in the center, were `1 − 1,93 cos(x) + 0,902 cos(2x) + 0,0322 cos(4x)`, with `x = 2πi/(N−1)`. The reconstruction of normalized weights had maximum residue of 8,7 × 10−18 V. The observation is valid for the DLL and the size tested. Local data on `.work/vendor-fft/impulse-windows.csv` and `.work/vendor-fft/impulse-pair-windows.csv`.

Execute `python tools/check_vendor_fft_corpus.py <differential.jsonl>` to check the 36 spectrum pairs. The script calculates DFTs directly for the six windows with the weights and normalization of each implementation. Compares all linear bins with absolute tolerance of 1 μV, including Nyquist in the LibreScope. The direct comparison in dB covers bins whose reference amplitude is at least 0,1 μV, with tolerance of 0,0001 dB. The comparison between the two scales of each implementation also covers the bins below that threshold.

In 18 linear/dB DLL pairs, positive amplitudes followed `20 log10(magnitude)`. Zero magnitude bins repeated reading in dB of the last positive bin. In DC rectangular 1 V, 511 null bins repeated 6,0206 dB. A DC scan between 0 and 10 μV observed 0 dB for zero input and −1.993,98 dB for 10−100 V, confirming the absence of a fixed floor in this range. LibreScope displays −120 dB for magnitudes up to 10−12 V. Scan data on `.work/vendor-fft/db-floor.csv`.

In the ae4b459 review, I re-executed the Windows x86 probe in N=1.024 with the HTFFTDll.dll of the hash above. The 36 pairs passed the DFT verifier. The maximum difference between the new magnitudes and the different-n1024.jsonl was zero in both implementations. Differential local output-ae4b459.jsonl with SHA-256 76e96c492ae0ff194aee2f06791979a4ccfe56a3b172c637ce363a39fd070530.

### Signal on Nyquist frequency

The `--nyquist` argument adds to the probe a signal that alternates +1 V and −1 V to each sample. Run `vendor_fft_probe <DLL> <N> --nyquist` and pass JSONL to `check_vendor_fft_corpus.py <JSONL> <N> --nyquist`. In Windows x86, the DLL identified above and the LibreScope passed the DFT independent references to N of 256, 512, 1.024 and 2.048. They were 48 pairs by size, with six windows and two scales.

With rectangular window and linear scale, the DLL returned zero in all its N/2 bins for this signal. The LibreScope returned 1 V peak in the N/2 bin, which is included in its output. The other windows were checked against their own weighting references. In N=256, the previous modes also passed with 36 pairs in standard mode and 48 with `--impulse`.

### Two coherent tones

Pass `--two-tone` to the probe and verifier to add the sum of two SENoids of 1 V and 0.25 V peak in the 32 and 79 bins. In Windows MinGW x86 Release, the DLL of the hash above and the LibreScope passed in comparison with DFT direct to N of 256, 512, 1.024 and 2.048. They are 48 pairs by size, of which 12 exercise both tones, covering six windows and two scales. JSONLs locals in `.work/vendor-fft/two-tone-*.jsonl`.

In `cfa9425d`, the re-execution of N=512 approved the default modes, impulse and Nyquist. The standard JSONLs and impulse maintained the documented SHA-256. As a negative control of the new mode, zeroing the 79 bin from the rectangular linear output of the LibreScope made the verifier return code 1 and specify precisely the changed bin. The changed control is only in `.work/vendor-fft/two-tone-512-invalid.jsonl`.

### CH1 of a archived USB capture

Use `256 --archived-ch1` in the probe and verifier to add the first 256 samples of CH1 batch 47 of `captura1.pcapng`. The signal includes the transition between the two banks USB. Both receive ADC codes of 12 bits normalized by `(adc − 2048) / 2048`. This value serves to spectral comparison and does not represent calibrated voltage. On Windows MinGW x86, all 48 pairs passed on direct DFT, including 12 pairs of the archived signal. O JSONL local `.work/vendor-fft/archived-ch1-256.jsonl` tem SHA-256 `3eaeb27525be71a26dd3bcf7df8313ed48b441a7e58bcbcfbe8ec4e91c645f2`.
